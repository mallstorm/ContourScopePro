plugins {
    id("contour.android.library")
}

android {
    namespace = "ms.contour.scope.core.common"
}

dependencies {
    api(libs.coroutines.android)
}
