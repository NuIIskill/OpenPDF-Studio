# Only what nobody calls is left out. Names stay, native code and crash reports need them.
-dontobfuscate
-keepattributes SourceFile,LineNumberTable,*Annotation*
-keep class org.qtproject.** { *; }
-keep class com.openpdfstudio.** { *; }
-dontwarn **
