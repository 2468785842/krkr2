@file:JvmName("KrkrTextInput")

package org.libsdl.app

// Top-level function keeps the static JNI symbol
// `Java_org_libsdl_app_KrkrTextInput_commit` used by the patched SDL Java sources.
external fun commit(value: String)
