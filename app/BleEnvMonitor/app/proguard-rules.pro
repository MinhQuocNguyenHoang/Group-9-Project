# Keep MPAndroidChart & Room models intact if R8 is ever enabled
-keep class com.github.mikephil.charting.** { *; }
-keep class com.hcmus.bleenvmonitor.data.local.** { *; }
