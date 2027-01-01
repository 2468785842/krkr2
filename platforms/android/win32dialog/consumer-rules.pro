# The engine resolves the factory and session methods by their JNI names.
-keepclassmembers class * extends android.app.Activity {
    org.github.krkr2.win32dialog.Win32Dialog createWin32Dialog(java.lang.String, int, int, int);
}
-keep class org.github.krkr2.win32dialog.Win32Dialog { public *; }
-keep class org.github.krkr2.win32dialog.Win32Dialog$Event { public *; }
