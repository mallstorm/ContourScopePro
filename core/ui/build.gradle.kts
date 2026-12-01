plugins {
    id("contour.android.library")
    alias(libs.plugins.kotlin.compose)
}

android {
    namespace = "ms.contour.scope.core.ui"
    buildFeatures { compose = true }
}

dependencies {
    api(project(":core:common"))
    api(platform(libs.compose.bom))
    api(libs.compose.ui)
    api(libs.compose.foundation)
    api(libs.compose.material3)
    api(libs.compose.icons)
    api(libs.lifecycle.viewmodel.compose)
}
