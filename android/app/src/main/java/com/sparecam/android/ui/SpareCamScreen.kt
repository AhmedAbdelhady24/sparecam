package com.sparecam.android.ui

import android.Manifest
import android.content.ComponentName
import android.content.Context
import android.content.Intent
import android.content.ServiceConnection
import android.content.pm.PackageManager
import android.os.Build
import android.os.IBinder
import androidx.camera.core.Preview
import androidx.camera.view.PreviewView
import androidx.compose.ui.Alignment
import androidx.compose.foundation.background
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.safeDrawing
import androidx.compose.foundation.layout.windowInsetsPadding
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Button
import androidx.compose.material3.Card
import androidx.compose.material3.CardDefaults
import androidx.compose.material3.FilterChip
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Slider
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.viewinterop.AndroidView
import androidx.core.content.ContextCompat
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import com.sparecam.android.protocol.ControlState
import com.sparecam.android.service.StreamService
import com.sparecam.android.service.StreamUiState
import com.sparecam.android.ui.theme.SpareCamTheme

@Composable
fun SpareCamApp() {
    SpareCamTheme {
        val context = LocalContext.current
        var service by remember { mutableStateOf<StreamService?>(null) }
        DisposableEffect(Unit) {
            val connection = object : ServiceConnection {
                override fun onServiceConnected(name: ComponentName?, binder: IBinder?) {
                    service = (binder as StreamService.LocalBinder).service
                }

                override fun onServiceDisconnected(name: ComponentName?) {
                    service = null
                }
            }
            context.bindService(Intent(context, StreamService::class.java), connection, Context.BIND_AUTO_CREATE)
            onDispose {
                service?.surfaceProvider = null
                context.unbindService(connection)
            }
        }
        var ui by remember { mutableStateOf(StreamUiState()) }
        LaunchedEffect(service) {
            service?.state?.collect { ui = it }
        }
        val permissions = rememberLauncherForActivityResult(ActivityResultContracts.RequestMultiplePermissions()) { granted ->
            if (granted.values.all { it }) {
                startStreamService(context)
                service?.startStreaming()
            }
        }
        SpareCamScreen(
            state = ui,
            onStart = {
                val needed = requiredPermissions(context)
                if (needed.isEmpty()) {
                    startStreamService(context)
                    service?.startStreaming()
                } else {
                    permissions.launch(needed)
                }
            },
            onStop = { stopStreamService(context) },
            onControl = { next -> service?.updateControl(next, fromNetwork = false) },
            onPreview = { provider -> service?.surfaceProvider = provider },
        )
    }
}

@Composable
private fun SpareCamScreen(
    state: StreamUiState,
    onStart: () -> Unit,
    onStop: () -> Unit,
    onControl: (ControlState) -> Unit,
    onPreview: (Preview.SurfaceProvider) -> Unit,
) {
    BoxWithConstraints(
        Modifier
            .fillMaxSize()
            .background(MaterialTheme.colorScheme.background)
            .windowInsetsPadding(WindowInsets.safeDrawing)
            .padding(20.dp),
    ) {
        val wide = maxWidth > 800.dp
        if (wide) {
            Row(horizontalArrangement = Arrangement.spacedBy(20.dp)) {
                Column(Modifier.weight(1.1f)) {
                    Header(state, onStart, onStop)
                    Spacer(Modifier.height(16.dp))
                    PreviewCard(state.running, onPreview, Modifier.fillMaxWidth().height(420.dp))
                }
                Column(Modifier.weight(0.9f).verticalScroll(rememberScrollState())) {
                    ConnectionCard(state)
                    Spacer(Modifier.height(12.dp))
                    Controls(state, onControl)
                }
            }
        } else {
            Column(Modifier.verticalScroll(rememberScrollState()), verticalArrangement = Arrangement.spacedBy(12.dp)) {
                Header(state, onStart, onStop)
                PreviewCard(state.running, onPreview, Modifier.fillMaxWidth().height(280.dp))
                ConnectionCard(state)
                Controls(state, onControl)
            }
        }
    }
}

@Composable
private fun Header(state: StreamUiState, onStart: () -> Unit, onStop: () -> Unit) {
    Text("SpareCam", style = MaterialTheme.typography.displaySmall, fontWeight = FontWeight.SemiBold)
    Text(
        "This phone becomes a camera your computer can select.",
        style = MaterialTheme.typography.bodyLarge,
        color = MaterialTheme.colorScheme.onSurfaceVariant,
    )
    Spacer(Modifier.height(12.dp))
    if (state.running) {
        OutlinedButton(onClick = onStop, modifier = Modifier.fillMaxWidth().height(56.dp), shape = MaterialTheme.shapes.extraLarge) {
            Text("Stop")
        }
    } else {
        Button(onClick = onStart, modifier = Modifier.fillMaxWidth().height(56.dp), shape = MaterialTheme.shapes.extraLarge) {
            Text("Start camera")
        }
    }
    if (state.status.isNotBlank()) {
        Spacer(Modifier.height(8.dp))
        Text(state.status, style = MaterialTheme.typography.labelLarge, color = MaterialTheme.colorScheme.primary)
    }
}

@Composable
private fun PreviewCard(running: Boolean, onPreview: (Preview.SurfaceProvider) -> Unit, modifier: Modifier) {
    Card(modifier, shape = MaterialTheme.shapes.extraLarge, colors = CardDefaults.cardColors(containerColor = MaterialTheme.colorScheme.surfaceContainer)) {
        if (!running) {
            Column(Modifier.fillMaxSize().padding(24.dp), verticalArrangement = Arrangement.Center) {
                Text("Preview starts when the camera is on.", style = MaterialTheme.typography.titleMedium)
            }
        } else {
            AndroidView(
                modifier = Modifier.fillMaxSize().clip(RoundedCornerShape(28.dp)),
                factory = { context ->
                    PreviewView(context).apply {
                        scaleType = PreviewView.ScaleType.FILL_CENTER
                        implementationMode = PreviewView.ImplementationMode.COMPATIBLE
                        onPreview(surfaceProvider)
                    }
                },
                update = { view -> onPreview(view.surfaceProvider) },
            )
        }
    }
}

@Composable
private fun ConnectionCard(state: StreamUiState) {
    Card(shape = MaterialTheme.shapes.large) {
        Column(Modifier.padding(20.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
            Text("Connection", style = MaterialTheme.typography.titleLarge)
            Text(state.deviceName.ifBlank { "This phone" })
            Text(if (state.ip.isBlank()) "No Wi-Fi address yet" else "${state.ip}:${state.port}")
            Text(if (state.usbConnected) "USB cable detected. On the computer, use Connect with USB." else "USB cable not detected. Wi-Fi still works.")
            Text("Pairing code", style = MaterialTheme.typography.labelLarge)
            Text(
                state.pairingCode.ifBlank { "------" },
                style = MaterialTheme.typography.displaySmall,
                fontFamily = FontFamily.Monospace,
                fontWeight = FontWeight.Bold,
            )
            Text(
                if (state.clientConnected) "A computer is receiving this camera." else "Type this code in the desktop app.",
                color = MaterialTheme.colorScheme.onSurfaceVariant,
            )
        }
    }
}

@Composable
private fun Controls(state: StreamUiState, onControl: (ControlState) -> Unit) {
    val control = state.control
    Card(shape = MaterialTheme.shapes.large) {
        Column(Modifier.padding(20.dp), verticalArrangement = Arrangement.spacedBy(12.dp)) {
            Text("Camera", style = MaterialTheme.typography.titleLarge)
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                Choice("Back", control.facing == "back") { onControl(control.copy(facing = "back")) }
                Choice("Front", control.facing == "front") { onControl(control.copy(facing = "front", torch = false)) }
            }
            Row(verticalAlignment = Alignment.CenterVertically, modifier = Modifier.fillMaxWidth()) {
                Text("Torch", modifier = Modifier.weight(1f))
                Switch(checked = control.torch, onCheckedChange = { onControl(control.copy(torch = it)) }, enabled = control.facing == "back")
            }
            Row(verticalAlignment = Alignment.CenterVertically, modifier = Modifier.fillMaxWidth()) {
                Text("Microphone", modifier = Modifier.weight(1f))
                Switch(checked = control.mic, onCheckedChange = { onControl(control.copy(mic = it)) })
            }
            Text("Zoom ${"%.1f".format(control.zoom)}")
            Slider(
                value = control.zoom.toFloat(),
                onValueChange = { onControl(control.copy(zoom = it.toDouble())) },
                valueRange = 1f..state.maxZoom.coerceAtLeast(1.1f),
            )
            Text("Exposure ${"%.1f".format(control.ev)}")
            Slider(
                value = control.ev.toFloat(),
                onValueChange = { onControl(control.copy(ev = it.toDouble())) },
                valueRange = -2f..2f,
            )
            Text("White balance")
            ChipRow(
                listOf("auto", "daylight", "cloudy", "tungsten", "fluorescent"),
                control.whiteBalance,
            ) { onControl(control.copy(whiteBalance = it)) }
            Text("Look", style = MaterialTheme.typography.titleLarge)
            ChipRow(listOf("latency", "balanced", "quality"), control.preset) { preset ->
                onControl(control.copy(preset = preset).apply { applyPreset() })
            }
            Text("Resolution")
            ChipRow(listOf("480p", "720p", "1080p"), "${if (control.height == 1080) 1080 else if (control.height == 480) 480 else 720}p") {
                val next = when (it) {
                    "480p" -> control.copy(width = 640, height = 480)
                    "1080p" -> control.copy(width = 1920, height = 1080)
                    else -> control.copy(width = 1280, height = 720)
                }
                onControl(next)
            }
            Text("Frames per second")
            ChipRow(listOf("15", "24", "30"), control.fps.toString()) { onControl(control.copy(fps = it.toInt())) }
            Text("JPEG quality ${control.jpegQuality}")
            Slider(
                value = control.jpegQuality.toFloat(),
                onValueChange = { onControl(control.copy(jpegQuality = it.toInt())) },
                valueRange = 30f..90f,
            )
            Text("Buffer")
            ChipRow(listOf("latest", "smooth"), control.buffer) { onControl(control.copy(buffer = it)) }
            Text(
                "Latency keeps the newest frame only. Smooth holds a short queue when the network stalls.",
                color = MaterialTheme.colorScheme.onSurfaceVariant,
            )
        }
    }
}

@Composable
private fun Choice(label: String, selected: Boolean, onClick: () -> Unit) {
    if (selected) {
        Button(onClick = onClick, shape = MaterialTheme.shapes.large) { Text(label) }
    } else {
        OutlinedButton(onClick = onClick, shape = MaterialTheme.shapes.large) { Text(label) }
    }
}

@Composable
private fun ChipRow(options: List<String>, selected: String, onSelect: (String) -> Unit) {
    Row(Modifier.horizontalScroll(rememberScrollState()), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        options.forEach { option ->
            FilterChip(selected = option == selected, onClick = { onSelect(option) }, label = { Text(option) })
        }
    }
}

private fun startStreamService(context: Context) {
    val intent = Intent(context, StreamService::class.java).setAction(StreamService.ACTION_START)
    ContextCompat.startForegroundService(context, intent)
}

private fun stopStreamService(context: Context) {
    context.startService(Intent(context, StreamService::class.java).setAction(StreamService.ACTION_STOP))
    context.stopService(Intent(context, StreamService::class.java))
}

private fun requiredPermissions(context: Context): Array<String> {
    val needed = mutableListOf(Manifest.permission.CAMERA, Manifest.permission.RECORD_AUDIO)
    if (Build.VERSION.SDK_INT >= 33) needed += Manifest.permission.POST_NOTIFICATIONS
    return needed.filter {
        ContextCompat.checkSelfPermission(context, it) != PackageManager.PERMISSION_GRANTED
    }.toTypedArray()
}
