# ProGuard rules for AROKING MIRROR 120

# Keep MediaCodec and reflection-accessible multimedia classes
-keep class android.media.** { *; }
-keep class com.aroking.mirror.encoder.** { *; }
-keep class com.aroking.mirror.transport.** { *; }
-keep class com.aroking.mirror.capture.** { *; }
-keep class com.aroking.mirror.gaming.** { *; }
-keep class com.aroking.mirror.monitor.** { *; }
-keep class com.aroking.mirror.ui.** { *; }

# Keep ViewBinding generated classes
-keepclassmembers class * implements androidx.viewbinding.ViewBinding {
    public static * inflate(...);
    public static * bind(...);
}

# Coroutines reflection
-keepnames class kotlinx.coroutines.internal.MainDispatcherFactory { *; }
-keepnames class kotlinx.coroutines.CoroutineExceptionHandler { *; }
-keepclassmembernames class kotlinx.** {
    volatile <fields>;
}

# Don't obfuscate Parcelables / Serializable
-keepclassmembers class * implements android.os.Parcelable {
    public static final ** CREATOR;
}

