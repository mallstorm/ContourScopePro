plugins {
    id("contour.android.library")
}

android {
    namespace = "ms.contour.scope.core.network"
}

dependencies {
    implementation("com.squareup.okhttp3:okhttp:4.12.0")
    testImplementation(libs.junit)
}
