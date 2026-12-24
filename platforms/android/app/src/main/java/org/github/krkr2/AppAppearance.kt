package org.github.krkr2

import android.content.Context
import android.content.res.Configuration
import android.os.Build
import android.os.LocaleList
import java.util.Locale

// Shared app preferences and the configuration override used by processes that
// host a plain Activity (GameActivity/SDLActivity) instead of an AppCompat one.
internal object AppAppearance {
    const val PREFS = "app_preferences"
    const val KEY_LANGUAGE = "app_language"
    const val KEY_THEME = "app_theme"

    fun canonicalLanguage(tag: String?): String {
        if (tag.isNullOrEmpty()) return ""
        val locale = Locale.forLanguageTag(tag.replace('_', '-'))
        return when (locale.language) {
            "zh" -> "zh-CN"
            "ja" -> "ja"
            "ko" -> "ko"
            "en" -> "en"
            else -> locale.language
        }
    }

    fun savedLanguage(context: Context): String =
        canonicalLanguage(context.getSharedPreferences(PREFS, Context.MODE_PRIVATE)
            .getString(KEY_LANGUAGE, ""))

    fun savedTheme(context: Context): String {
        val theme = context.getSharedPreferences(PREFS, Context.MODE_PRIVATE)
            .getString(KEY_THEME, "")
        return if (theme == "light" || theme == "dark") theme ?: "" else ""
    }

    fun localizedContext(base: Context): Context {
        val language = savedLanguage(base)
        val theme = savedTheme(base)
        if (language.isEmpty() && theme.isEmpty()) return base
        val config = Configuration(base.resources.configuration)
        if (language.isNotEmpty()) {
            val locale = Locale.forLanguageTag(language)
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.N) {
                config.setLocales(LocaleList(locale))
            } else {
                @Suppress("DEPRECATION")
                config.setLocale(locale)
            }
        }
        when (theme) {
            "light" -> config.uiMode =
                (config.uiMode and Configuration.UI_MODE_NIGHT_MASK.inv()) or
                    Configuration.UI_MODE_NIGHT_NO
            "dark" -> config.uiMode =
                (config.uiMode and Configuration.UI_MODE_NIGHT_MASK.inv()) or
                    Configuration.UI_MODE_NIGHT_YES
        }
        return base.createConfigurationContext(config)
    }

    fun isDarkTheme(context: Context): Boolean = when (savedTheme(context)) {
        "dark" -> true
        "light" -> false
        else -> (context.resources.configuration.uiMode and
            Configuration.UI_MODE_NIGHT_MASK) == Configuration.UI_MODE_NIGHT_YES
    }
}
