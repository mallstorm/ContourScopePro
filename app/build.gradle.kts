import java.security.MessageDigest

plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.android")
    id("org.jetbrains.kotlin.plugin.compose")
}

// Подпись. Релиз подписывается только секретным ключом из переменных CONTOUR_SIGNING_P12 / CONTOUR_SIGNING_PASSWORD
// (ключа в репозитории нет). Без них собирается неподписанный APK: его нельзя установить, пока он не подписан.
val releaseKey: String? = System.getenv("CONTOUR_SIGNING_P12")?.takeIf { it.isNotBlank() && file(it).exists() }

android {
    namespace = "ms.contour.scope"
    compileSdk = 36

    defaultConfig {
        applicationId = "ms.contour.scope"
        minSdk = 28
        targetSdk = 36
        // Номер сборки CI служит кодом версии: каждая новая сборка выше предыдущей, обновление ставится поверх.
        versionCode = System.getenv("GITHUB_RUN_NUMBER")?.toIntOrNull() ?: 1
        versionName = "1.10.85"
        ndk { abiFilters += "arm64-v8a" }
    }

    signingConfigs {
        if (releaseKey != null) create("release") {
            storeFile = file(releaseKey)
            storePassword = System.getenv("CONTOUR_SIGNING_PASSWORD")
            keyAlias = "contour"
            keyPassword = System.getenv("CONTOUR_SIGNING_PASSWORD")
            storeType = "PKCS12"
            enableV1Signing = true; enableV2Signing = true; enableV3Signing = true
        }
    }

    buildTypes {
        release {
            // R8 выключен намеренно: нативные Xray/HEV вызывают Java-классы по именам.
            isMinifyEnabled = false
            if (releaseKey != null) signingConfig = signingConfigs.getByName("release")
        }
        debug { applicationIdSuffix = ".debug" }
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
    kotlinOptions { jvmTarget = "17" }
    buildFeatures { compose = true }
    // Модели ML Kit (tflite) читаются прямо из APK и не должны быть сжаты.
    androidResources { noCompress += listOf("tflite", "lite") }
    // Максимальная совместимость установщиков (в том числе Xiaomi/HyperOS): без блока зависимостей Google Play и со сжатым dex.
    dependenciesInfo { includeInApk = false; includeInBundle = false }
    packaging {
        jniLibs { useLegacyPackaging = true; keepDebugSymbols += "**/libtor.so"; keepDebugSymbols += "**/libusque_exec.so" }
        dex { useLegacyPackaging = true }
        resources { excludes += setOf("META-INF/{AL2.0,LGPL2.1}", "META-INF/versions/9/OSGI-INF/MANIFEST.MF") }
    }
    lint { checkReleaseBuilds = true; abortOnError = true; disable += "UnsafeOptInUsageError" }
    testOptions { unitTests.isReturnDefaultValues = true; unitTests.isIncludeAndroidResources = true }
}

tasks.withType<JavaCompile>().configureEach { options.encoding = "UTF-8"; options.compilerArgs.add("-Xlint:-options") }
tasks.withType<Test>().configureEach {
    // Robolectric's TLS server fixture on JDK 17 uses InetAddress through reflection.
    jvmArgs("--add-opens=java.base/java.net=ALL-UNNAMED")
    // Снимки экранов из тестов интерфейса: CI кладёт их рядом с журналом сборки.
    systemProperty("contour.ui.snapshots", layout.buildDirectory.dir("ui-snapshots").get().asFile.absolutePath)
    // CI prefetches SDK images with retries and checksum verification.
    // Robolectric's default runtime fetcher otherwise hits repo1.maven.org
    // for every test JVM and may return HTTP 429 / 5xx even when Gradle
    // itself resolved all dependencies successfully.
    if (System.getenv("CI") == "true") {
        systemProperty("robolectric.dependency.dir", rootProject.file(".robolectric-sdk-cache").absolutePath)
        systemProperty("robolectric.offline", "true")
    }
}

// ── Обход DPI: исходники byedpi (MIT) собираются NDK-clang в исполняемый файл libciadpi_exec.so (arm64).
// Он упаковывается как jni-библиотека, распаковывается в nativeLibraryDir и запускается отдельным процессом.
val ciadpiOut = layout.buildDirectory.dir("ciadpi/jniLibs/arm64-v8a")
val buildCiadpi = tasks.register("buildCiadpi") {
    val sources = layout.projectDirectory.dir("src/main/cpp/byedpi")
    inputs.dir(sources)
    outputs.dir(ciadpiOut)
    doLast {
        val roots = listOfNotNull(System.getenv("ANDROID_NDK_HOME"), System.getenv("ANDROID_NDK_LATEST_HOME"), System.getenv("ANDROID_NDK_ROOT"))
            .map { File(it) }.toMutableList()
        listOfNotNull(System.getenv("ANDROID_HOME"), System.getenv("ANDROID_SDK_ROOT")).forEach { sdk ->
            File(sdk, "ndk").listFiles()?.filter { it.isDirectory }?.sortedByDescending { it.name }?.let { roots.addAll(it) }
        }
        val os = System.getProperty("os.name").lowercase()
        val host = when { os.contains("win") -> "windows-x86_64"; os.contains("mac") -> "darwin-x86_64"; else -> "linux-x86_64" }
        val clang = roots.map { File(it, "toolchains/llvm/prebuilt/$host/bin/aarch64-linux-android28-clang" + if (os.contains("win")) ".cmd" else "") }
            .firstOrNull { it.exists() } ?: throw GradleException("Не найден Android NDK (ANDROID_NDK_HOME): он нужен для сборки byedpi")
        val out = ciadpiOut.get().asFile.also { it.mkdirs() }
        val files = listOf("conev", "desync", "extend", "main", "mpool", "packets", "proxy").map { File(sources.asFile, "$it.c").absolutePath }
        val command = listOf(clang.absolutePath, "-O2", "-std=c99", "-D_DEFAULT_SOURCE", "-fPIE", "-pie", "-s", "-Wno-unused",
            "-Wl,-z,max-page-size=16384", "-I" + sources.asFile.absolutePath, "-o", File(out, "libciadpi_exec.so").absolutePath) + files
        val process = ProcessBuilder(command).redirectErrorStream(true).start()
        val log = process.inputStream.bufferedReader().readText()
        if (process.waitFor() != 0) throw GradleException("Сборка byedpi не удалась:\n$log")
    }
}
android.sourceSets.getByName("main").jniLibs.srcDir(layout.buildDirectory.dir("ciadpi/jniLibs"))
// Refuse accidental packaging with the older checked-in core. Native CI/local build must
// install both files from the pinned AAR before Android preBuild.
val verifyXrayCore = tasks.register("verifyXrayCore") {
    val core = layout.projectDirectory.file("src/main/jniLibs/arm64-v8a/libgojni.so")
    val bindings = layout.projectDirectory.file("libs/libv2ray.jar")
    inputs.files(core, bindings)
    doLast {
        val expected = "v1.260327.1-0.20260728075948-5ca6f4b7d4dc".toByteArray(Charsets.US_ASCII)
        val bytes = core.asFile.readBytes()
        var matched = false
        for (i in 0..(bytes.size - expected.size)) {
            if (bytes[i] != expected[0]) continue
            if (expected.indices.all { j -> bytes[i+j] == expected[j] }) { matched = true; break }
        }
        check(matched && bindings.asFile.length() > 0) {
            "Для 1.10.19 требуется Xray 26.7.28: сначала выполните native/build-xray.sh"
        }
    }
}
val verifyTorCore = tasks.register("verifyTorCore") {
    val core = layout.projectDirectory.file("src/main/jniLibs/arm64-v8a/libtor.so")
    inputs.file(core)
    doLast {
        val hash = MessageDigest.getInstance("SHA-256").digest(core.asFile.readBytes())
            .joinToString("") { "%02x".format(it.toInt() and 0xff) }
        check(hash == "2b75a5d76ee5baa739c1cf507252ce04f81d39fb3128117cf02e3c110598378e") {
            "Требуется проверенный Tor 0.4.9.18: выполните native/bundle-tor.sh"
        }
    }
}
val verifyUsqueCore = tasks.register("verifyUsqueCore") {
    val core = layout.projectDirectory.file("src/main/jniLibs/arm64-v8a/libusque_exec.so")
    inputs.file(core)
    doLast {
        val hash = MessageDigest.getInstance("SHA-256").digest(core.asFile.readBytes())
            .joinToString("") { "%02x".format(it.toInt() and 0xff) }
        check(hash == "23eea18dff2667940f36e9344cbfa67e385f4de29e81afab995372c5dc2de3f0") {
            "Требуется проверенный usque 5.0.0: выполните native/bundle-usque.sh"
        }
    }
}
tasks.named("preBuild") { dependsOn(buildCiadpi, verifyXrayCore, verifyTorCore, verifyUsqueCore) }

dependencies {
    implementation(project(":core:common"))
    implementation(project(":core:ui"))
    implementation(project(":core:network"))
    implementation(project(":core:storage"))

    implementation("org.osmdroid:osmdroid-android:6.1.20")
    implementation("org.jsoup:jsoup:1.19.1")
    implementation(files("libs/jsch-0.2.16.jar", "libs/libv2ray.jar"))

    implementation(platform("androidx.compose:compose-bom:2025.04.01"))
    implementation("androidx.compose.ui:ui")
    implementation("androidx.compose.foundation:foundation")
    implementation("androidx.compose.material3:material3")
    implementation("androidx.compose.material:material-icons-extended")
    implementation("androidx.core:core-ktx:1.15.0")
    implementation("androidx.activity:activity-compose:1.10.1")
    implementation("androidx.lifecycle:lifecycle-viewmodel-compose:2.8.7")
    implementation("androidx.lifecycle:lifecycle-runtime-compose:2.8.7")
    implementation("org.jetbrains.kotlinx:kotlinx-coroutines-android:1.10.1")
    implementation("androidx.work:work-runtime-ktx:2.10.0")
    implementation("io.coil-kt:coil-compose:2.7.0")
    implementation("cz.adaptech.tesseract4android:tesseract4android:4.9.0")   // OCR эмблемы канала (данные rus.traineddata в assets)

    implementation("androidx.camera:camera-camera2:1.4.1")                    // QR-сканер: камера
    implementation("androidx.camera:camera-lifecycle:1.4.1")
    implementation("androidx.camera:camera-view:1.4.1")
    implementation("com.google.mlkit:barcode-scanning:17.3.0")                // QR-сканер: распознавание на устройстве, без Google Play Services
    implementation("androidx.webkit:webkit:1.12.1")                           // ProxyController: WebView через локальный прокси Onion/I2P

    val media3 = "1.6.1"
    implementation("androidx.media3:media3-exoplayer:$media3")
    implementation("androidx.media3:media3-exoplayer-hls:$media3")
    implementation("androidx.media3:media3-exoplayer-dash:$media3")
    implementation("androidx.media3:media3-exoplayer-rtsp:$media3")
    implementation("androidx.media3:media3-datasource-okhttp:$media3")
    implementation("androidx.media3:media3-ui:$media3")

    testImplementation("androidx.compose.ui:ui-test-junit4")
    testImplementation("junit:junit:4.13.2")
    testImplementation("org.robolectric:robolectric:4.14.1")
    // Compile fixture against MINA; its FileSystemProvider must not be in the Robolectric runtime.
    testCompileOnly("org.apache.sshd:sshd-core:2.14.0")
    testCompileOnly("org.apache.sshd:sshd-sftp:2.14.0")
}


// MINA's installed SFTP FileSystemProvider is discovered by the JDK ServiceLoader.
// Running it in Robolectric's split classloader poisons native runtime initialization.
// Keep the independent real SSH server fixture in its own plain Java test JVM.
val sshFixtureRuntime by configurations.creating {
    isCanBeConsumed = false
    isCanBeResolved = true
}
dependencies {
    add(sshFixtureRuntime.name, "org.apache.sshd:sshd-core:2.14.0")
    add(sshFixtureRuntime.name, "org.apache.sshd:sshd-sftp:2.14.0")
}
tasks.withType<Test>().configureEach {
    if(name == "testReleaseUnitTest" || name == "testDebugUnitTest") {
        exclude("**/LiveSshClientTest*")
        doFirst {
            check(classpath.files.none { it.name.startsWith("sshd-") }) {
                "MINA SSH server fixture must be isolated from the Robolectric classpath"
            }
        }
    }
}
tasks.register<Test>("testReleaseSshFixture") {
    description = "Independent owned SSH/SFTP fixture in a plain JVM (no Robolectric sandbox)"
    group = "verification"
    val ordinary = tasks.named<Test>("testReleaseUnitTest")
    dependsOn(ordinary)
    testClassesDirs = ordinary.get().testClassesDirs
    classpath = ordinary.get().classpath + sshFixtureRuntime
    filter { includeTestsMatching("ms.contour.scope.net.LiveSshClientTest") }
    doFirst {
        check(classpath.files.any { it.name == "sshd-core-2.14.0.jar" } &&
            classpath.files.any { it.name == "sshd-sftp-2.14.0.jar" }) {
            "Independent SSH/SFTP server fixture is missing"
        }
    }
}
