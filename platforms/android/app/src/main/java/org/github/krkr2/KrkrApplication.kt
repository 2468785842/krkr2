package org.github.krkr2

import android.app.Application
import android.app.LocaleManager
import android.content.SharedPreferences
import android.os.Build
import android.os.LocaleList
import androidx.appcompat.app.AppCompatDelegate
import androidx.core.os.LocaleListCompat

class KrkrApplication : Application() {
    override fun onCreate() {
        super.onCreate()
        val prefs = appPreferences()
        var language = prefs.getString(KEY_LANGUAGE, "") ?: ""
        if (Build.VERSION.SDK_INT >= 33) {
            try {
                val manager = getSystemService(LocaleManager::class.java)
                if (manager != null) {
                    val locales: LocaleList = manager.applicationLocales
                    val systemTag = if (locales.isEmpty) "" else locales[0].toLanguageTag()
                    if (systemTag != language) {
                        language = systemTag
                        prefs.edit().putString(KEY_LANGUAGE, language).apply()
                    }
                }
            } catch (_: RuntimeException) {
            }
        }
        applyLanguage(language)
        applyTheme(prefs.getString(KEY_THEME, "") ?: "")
    }

    fun appPreferences(): SharedPreferences = getSharedPreferences(PREFS, MODE_PRIVATE)

    companion object {
        internal const val PREFS = "app_preferences"
        internal const val KEY_LANGUAGE = "app_language"
        internal const val KEY_THEME = "app_theme"

        internal fun applyTheme(theme: String?) {
            var mode = AppCompatDelegate.MODE_NIGHT_FOLLOW_SYSTEM
            if ("light" == theme) {
                mode = AppCompatDelegate.MODE_NIGHT_NO
            } else if ("dark" == theme) {
                mode = AppCompatDelegate.MODE_NIGHT_YES
            }
            AppCompatDelegate.setDefaultNightMode(mode)
        }

        internal fun applyLanguage(tag: String?) {
            val locales = if (tag.isNullOrEmpty()) {
                LocaleListCompat.getEmptyLocaleList()
            } else {
                LocaleListCompat.forLanguageTags(tag)
            }
            AppCompatDelegate.setApplicationLocales(locales)
        }
    }
}
