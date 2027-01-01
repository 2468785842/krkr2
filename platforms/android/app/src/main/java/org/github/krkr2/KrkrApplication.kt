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
        applyLanguage(synchronizeLanguage())
        applyTheme(AppAppearance.savedTheme(this))
    }

    private fun synchronizeLanguage(): String {
        var language = AppAppearance.savedLanguage(this)
        if (Build.VERSION.SDK_INT >= 33) {
            try {
                val manager = getSystemService(LocaleManager::class.java)
                val locales: LocaleList = manager?.applicationLocales ?: return language
                // Empty means the user reset the app to the system language
                // while the launcher was stopped. Clear the :game override too.
                val systemTag = if (locales.isEmpty) "" else AppAppearance.canonicalLanguage(locales[0].toLanguageTag())
                if (systemTag != language) {
                    language = systemTag
                    appPreferences().edit().putString(KEY_LANGUAGE, language).apply()
                }
            } catch (_: RuntimeException) {
            }
        }
        return language
    }

    fun appPreferences(): SharedPreferences = getSharedPreferences(PREFS, MODE_PRIVATE)

    companion object {
        internal const val PREFS = AppAppearance.PREFS
        internal const val KEY_LANGUAGE = AppAppearance.KEY_LANGUAGE
        internal const val KEY_THEME = AppAppearance.KEY_THEME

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
