package org.github.krkr2

internal object EngineSettings {
    init {
        System.loadLibrary("krkr2_settings")
    }

    // Rows are: id, CLI flag, accepted values, default value (tab separated).
    external fun schema(): Array<String>
    external fun probe(path: String, image: Int): ByteArray?
    external fun probeImages(path: String, images: IntArray): Array<ByteArray?>?
    external fun checkLaunch(arguments: Array<String>)
    external fun nativeGetBuildInfo(): String?
    external fun nativeExportDiagnostics(logDirectory: String, outputZip: String, detailsJson: String)
}
