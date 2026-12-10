package org.github.krkr2;

final class EngineSettings {
    static {
        System.loadLibrary("krkr2_settings");
    }

    private EngineSettings() {}

    // Rows are: id, CLI flag, accepted values, default value (tab separated).
    static native String[] schema();
    static native void checkLaunch(String[] arguments);
}
