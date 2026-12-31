use super::*;

#[derive(Clone, Debug)]
pub struct Setting {
    pub key: String,
    flag: String,
    pub accepted: String,
    pub default: String,
}
impl Setting {
    fn parse(row: &str) -> Result<Self> {
        let fields: Vec<_> = row.split('\t').collect();
        ensure!(
            fields.len() == 4 && fields[1].starts_with("--"),
            "invalid --list-settings row"
        );
        Ok(Self {
            key: fields[0].into(),
            flag: fields[1].into(),
            accepted: fields[2].into(),
            default: fields[3].into(),
        })
    }
    pub fn choices(&self) -> Vec<&str> {
        match self.accepted.as_str() {
            "bool" => vec!["false", "true"],
            "number from 0 to 1" => vec!["0", "0.25", "0.5", "0.75", "1"],
            "60" => vec!["60"],
            s if s.contains('|') => s.split('|').collect(),
            _ => vec![],
        }
    }
}

#[derive(Clone, Debug, Default, Deserialize, Serialize, PartialEq)]
#[serde(default)]
pub struct EngineOptions {
    pub values: HashMap<String, String>,
    pub arguments: String,
    pub startup: String,
}

impl EngineOptions {
    pub fn get<'a>(&'a self, spec: &'a Setting) -> &'a str {
        self.values.get(&spec.key).unwrap_or(&spec.default)
    }

    fn args(&self, schema: &[Setting]) -> Result<Vec<String>> {
        let mut args = vec![];
        for spec in schema {
            if spec.key == "user_language" {
                continue;
            }
            let Some(value) = self.values.get(&spec.key) else {
                continue;
            };
            ensure!(!value.contains('\0'), "invalid {}", spec.key);
            if spec.accepted == "number from 0 to 1" {
                ensure!(
                    (0.0..=1.0).contains(&value.parse::<f64>()?),
                    "invalid {}",
                    spec.key
                );
            } else if !spec.choices().is_empty() {
                ensure!(
                    spec.choices().contains(&value.as_str()),
                    "invalid {}",
                    spec.key
                );
            }
            if spec.accepted == "bool" {
                if value == "true" {
                    args.push(spec.flag.clone());
                }
            } else if value != &spec.default {
                args.push(format!("{}={}", spec.flag, value));
            }
        }
        if !self.arguments.trim().is_empty() {
            args.push("--".into());
            for line in self
                .arguments
                .lines()
                .map(str::trim)
                .filter(|s| !s.is_empty())
            {
                let name = line.split('=').next().unwrap();
                ensure!(
                    name.len() >= 2
                        && name.starts_with('-')
                        && !name.starts_with("--")
                        && !line.contains('\0')
                        && !matches!(name, "-log-dir" | "-forcelog"),
                    "Invalid engine option: {name}"
                );
                args.push(line.into());
            }
        }
        Ok(args)
    }
}

impl Store {
    pub fn startup_files(&self, id: Id) -> Result<Vec<String>> {
        let game = &self.library.games[*self.by_id.get(&id).context("missing game")?];
        let mut files = vec![];
        if game.path.is_dir() {
            for entry in fs::read_dir(&game.path)? {
                let entry = entry?;
                if entry.file_type()?.is_file()
                    && let Ok(name) = entry.file_name().into_string()
                    && matches!(
                        name.rsplit_once('.')
                            .map(|(_, ext)| ext.to_ascii_lowercase())
                            .as_deref(),
                        Some("tjs" | "xp" | "xp3")
                    )
                {
                    files.push(name);
                }
            }
        }
        files.sort();
        Ok(files)
    }
    pub fn schema(&self) -> Result<&[Setting]> {
        if self.schema.get().is_none() {
            let output = engine_command(&self.engine)
                .arg("--list-settings")
                .output()?;
            ensure!(output.status.success(), "--list-settings failed");
            let rows = std::str::from_utf8(&output.stdout)?
                .lines()
                .map(Setting::parse)
                .collect::<Result<Vec<_>>>()?;
            ensure!(!rows.is_empty(), "empty --list-settings");
            let _ = self.schema.set(rows);
        }
        Ok(self.schema.get().unwrap())
    }
    fn preferences(&self) -> Result<Value> {
        let path = self.disk.root.join("settings.json");
        if !path.try_exists()? {
            return Ok(json!({"version":1}));
        }
        let data: Value = serde_json::from_reader(File::open(path)?)?;
        ensure!(data["version"] == 1, "unsupported settings version");
        Ok(data)
    }
    pub fn theme(&self) -> Result<String> {
        Ok(self.preferences()?["theme"]
            .as_str()
            .unwrap_or("system")
            .into())
    }
    pub fn save_theme(&self, theme: &str) -> Result<()> {
        ensure!(
            matches!(theme, "light" | "dark" | "system"),
            "invalid theme"
        );
        self.save_preference("theme", theme)
    }
    pub(crate) fn save_preference(&self, key: &str, value: &str) -> Result<()> {
        let mut data = self.preferences()?;
        data[key] = json!(value);
        atomic(
            &self.disk.root.join("settings.json"),
            &serde_json::to_vec_pretty(&data)?,
        )
    }
    /// Per-game settings snapshot all global engine options on first edit.
    /// Playability metadata shares this file and must survive reset.
    pub fn options(&self, id: Option<Id>) -> Result<(EngineOptions, bool)> {
        if let Some(id) = id
            && let Some(v) = self.config(id)?.get("engine")
        {
            return Ok((serde_json::from_value(v.clone())?, true));
        }
        let data = self.preferences()?;
        Ok((
            match data.get("engine") {
                Some(v) => serde_json::from_value(v.clone())?,
                None => EngineOptions::default(),
            },
            false,
        ))
    }
    pub fn save_options(&self, id: Option<Id>, options: Option<&EngineOptions>) -> Result<()> {
        let (mut data, path) = if let Some(id) = id {
            (
                self.config(id)?,
                self.disk.root.join(format!("games/{id}/config.json")),
            )
        } else {
            (self.preferences()?, self.disk.root.join("settings.json"))
        };
        if let Some(options) = options {
            options.args(self.schema()?)?;
            if !options.startup.is_empty() {
                ensure!(
                    self.startup_files(id.context("startup requires a game")?)?
                        .contains(&options.startup),
                    "missing startup file"
                );
            }
            data["engine"] = serde_json::to_value(options)?;
        } else {
            data.as_object_mut().unwrap().remove("engine");
        }
        atomic(&path, &serde_json::to_vec_pretty(&data)?)
    }
    pub(crate) fn launch_settings(&self, id: Id) -> Result<(PathBuf, Vec<String>)> {
        let (options, _) = self.options(Some(id))?;
        let game = &self.library.games[self.by_id[&id]];
        let mut target = game.launch_target();
        let mut args = vec![];
        if let Some(lang) = self.saved_language().and_then(|s| Lang::parse(&s)) {
            args.push(format!("--user-language={}", lang.code()));
        }
        if options != EngineOptions::default() {
            args.extend(options.args(self.schema()?)?);
        }
        if !options.startup.is_empty() {
            ensure!(
                self.startup_files(id)?.contains(&options.startup),
                "missing startup file"
            );
            target = game.path.join(&options.startup);
            if options.startup.to_ascii_lowercase().ends_with(".tjs") {
                args.retain(|s| !s.starts_with("-startup=") && s != "-startup");
                if !args.iter().any(|s| s == "--") {
                    args.push("--".into());
                }
                args.push(format!("-startup={}", options.startup));
            }
        }
        Ok((target, args))
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn inherited_options_preserve_playability_and_preferences() -> Result<()> {
        let tmp = tempfile::tempdir()?;
        let a = Id::new_v4();
        let b = Id::new_v4();
        fs::write(
            tmp.path().join("library.json"),
            json!({"version":1,"games":[
                {"id":a,"path":tmp.path().join("a")},{"id":b,"path":tmp.path().join("b")}
            ]})
            .to_string(),
        )?;
        let mut store = Store::open(tmp.path().into(), std::env::current_exe()?)?;
        store
            .schema
            .set(vec![
                Setting::parse("show_fps\t--show-fps\tbool\tfalse")?,
                Setting::parse("sr_mode\t--sr-mode\toff|fsr1|lanczos\toff")?,
            ])
            .unwrap();
        store.confirm_playable(a, true)?;
        store.save_language("en_US")?;
        store.set_favorites_only(true)?;
        let mut options = EngineOptions::default();
        options.values.insert("show_fps".into(), "true".into());
        store.save_options(None, Some(&options))?;
        let (mut scoped, independent) = store.options(Some(a))?;
        assert!(!independent);
        scoped.arguments = "-foo=two words\n-bar".into();
        scoped.values.insert("sr_mode".into(), "fsr1".into());
        store.save_options(Some(a), Some(&scoped))?;
        store.save_options(None, None)?;
        assert_eq!(
            store.launch_settings(a)?.1,
            [
                "--user-language=en_US",
                "--show-fps",
                "--sr-mode=fsr1",
                "--",
                "-foo=two words",
                "-bar"
            ]
        );
        assert_eq!(store.launch_settings(b)?.1, ["--user-language=en_US"]);
        let root = tmp.path().join("a");
        fs::create_dir_all(&root)?;
        fs::write(root.join("entry.tjs"), [])?;
        scoped.startup = "../entry.tjs".into();
        assert!(store.save_options(Some(a), Some(&scoped)).is_err());
        fs::write(root.join("data.xp3"), [])?;
        scoped.startup = "data.xp3".into();
        scoped.arguments = "-startup=custom.tjs".into();
        store.save_options(Some(a), Some(&scoped))?;
        let (target, args) = store.launch_settings(a)?;
        assert_eq!(target, root.join("data.xp3"));
        assert_eq!(args.last().unwrap(), "-startup=custom.tjs");
        scoped.startup = "entry.tjs".into();
        store.save_options(Some(a), Some(&scoped))?;
        let (target, args) = store.launch_settings(a)?;
        assert_eq!(target, root.join("entry.tjs"));
        assert_eq!(
            args.iter().filter(|a| a.starts_with("-startup=")).count(),
            1
        );
        assert_eq!(args.last().unwrap(), "-startup=entry.tjs");
        scoped.arguments = "--control".into();
        assert!(store.save_options(Some(a), Some(&scoped)).is_err());
        assert!(store.options(Some(a))?.1);
        store.save_options(Some(a), None)?;
        assert_eq!(store.options(Some(a))?, store.options(None)?);
        assert_eq!(store.config(a)?["playable"], true);
        assert!(store.favorites_only()?);
        Ok(())
    }
}
