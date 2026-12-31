plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.plugin.compose")
}

android {
    namespace = "com.sparecam.android"
    compileSdk = 37

    defaultConfig {
        applicationId = "com.sparecam.android"
        minSdk = 24
        targetSdk = 35
        versionCode = 3
        versionName = "0.1.7"
        testInstrumentationRunner = "androidx.test.runner.AndroidJUnitRunner"
    }

    // ponytail: CI sets SPARECAM_KEYSTORE_FILE so every Actions APK shares one cert. Local debug stays on ~/.android/debug.keystore.
    val ciKeystore = System.getenv("SPARECAM_KEYSTORE_FILE")
    signingConfigs {
        if (!ciKeystore.isNullOrBlank()) {
            create("ci") {
                storeFile = file(ciKeystore)
                storePassword = System.getenv("SPARECAM_KEYSTORE_PASSWORD")
                keyAlias = System.getenv("SPARECAM_KEY_ALIAS")
                keyPassword = System.getenv("SPARECAM_KEY_PASSWORD")
            }
        }
    }

    buildTypes {
        debug {
            if (!ciKeystore.isNullOrBlank()) {
                signingConfig = signingConfigs.getByName("ci")
            }
        }
        release {
            isMinifyEnabled = false
            if (!ciKeystore.isNullOrBlank()) {
                signingConfig = signingConfigs.getByName("ci")
            }
        }
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }

    buildFeatures {
        compose = true
    }

    testOptions {
        unitTests.isReturnDefaultValues = true
    }
}

dependencies {
    val camera = "1.4.1"
    implementation("androidx.core:core-ktx:1.15.0")
    implementation("androidx.activity:activity-compose:1.9.3")
    implementation("androidx.lifecycle:lifecycle-runtime-ktx:2.8.7")
    implementation("androidx.lifecycle:lifecycle-service:2.8.7")
    implementation("androidx.compose.ui:ui:1.12.0")
    implementation("androidx.compose.ui:ui-tooling-preview:1.12.0")
    implementation("androidx.compose.material3:material3:1.5.0")
    implementation("androidx.compose.material:material-icons-extended:1.7.8")
    implementation("androidx.camera:camera-core:$camera")
    implementation("androidx.camera:camera-camera2:$camera")
    implementation("androidx.camera:camera-lifecycle:$camera")
    implementation("androidx.camera:camera-view:$camera")
    debugImplementation("androidx.compose.ui:ui-tooling:1.12.0")
    testImplementation("junit:junit:4.13.2")
}
