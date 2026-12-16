package com.sparecam.android.ui

import android.Manifest
import android.app.Activity
import android.content.ComponentName
import android.content.Context
import android.content.ContextWrapper
import android.content.Intent
import android.content.ServiceConnection
import android.content.pm.PackageManager
import android.os.Build
import android.os.IBinder
import android.view.WindowManager
import androidx.camera.core.Preview
import androidx.camera.view.PreviewView
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.gestures.detectDragGestures
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.RowScope
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawing
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.windowInsetsPadding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Cameraswitch
import androidx.compose.material.icons.filled.Check
import androidx.compose.material.icons.filled.FlashOff
import androidx.compose.material.icons.filled.FlashOn
import androidx.compose.material.icons.filled.Flip
import androidx.compose.material.icons.filled.Link
import androidx.compose.material.icons.filled.PhotoCamera
import androidx.compose.material.icons.filled.Tune
import androidx.compose.material.icons.outlined.Link
import androidx.compose.material.icons.outlined.PhotoCamera
import androidx.compose.material.icons.outlined.Tune
import androidx.compose.material3.FilterChip
import androidx.compose.material3.Icon
import androidx.compose.material3.FilterChipDefaults
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.NavigationBar
import androidx.compose.material3.NavigationBarItem
import androidx.compose.material3.NavigationBarItemDefaults
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Slider
import androidx.compose.material3.SliderDefaults
import androidx.compose.material3.Switch
import androidx.compose.material3.SwitchDefaults
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.platform.LocalView
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.compose.ui.viewinterop.AndroidView
import androidx.core.content.ContextCompat
import androidx.core.view.WindowCompat
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import com.sparecam.android.desk.DeskCorner
import com.sparecam.android.desk.DeskPresets
import com.sparecam.android.desk.deskCorners
import com.sparecam.android.desk.nearestCornerIndex
import com.sparecam.android.desk.withDeskCorner
import com.sparecam.android.desk.withDeskPreset
import com.sparecam.android.protocol.ControlState
import com.sparecam.android.service.StreamService
import com.sparecam.android.service.StreamUiState
import com.sparecam.android.ui.theme.SpareCamTheme

private enum class Page { Camera, Connect, Picture }

@Composable
fun SpareCamApp() {
    SpareCamTheme {
        val context = LocalContext()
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
private fun LocalContext(): Context = androidx.compose.ui.platform.LocalContext.current

@Composable
private fun SpareCamScreen(
    state: StreamUiState,
    onStart: () -> Unit,
    onStop: () -> Unit,
    onControl: (ControlState) -> Unit,
    onPreview: (Preview.SurfaceProvider?) -> Unit,
) {
    var page by remember { mutableStateOf(Page.Camera) }
    var calibrating by remember { mutableStateOf(false) }
    val screenLight = state.running && state.control.facing == "front" && state.control.torch && page == Page.Camera
    ScreenBrightness(screenLight)
    if (page == Page.Camera) {
        CameraStage(
            state = state,
            onStart = onStart,
            onStop = onStop,
            onControl = onControl,
            onPreview = onPreview,
            calibrating = calibrating,
            onCalibratingChange = { calibrating = it },
            onPage = {
                calibrating = false
                page = it
            },
        )
    } else {
        Scaffold(
            containerColor = MaterialTheme.colorScheme.background,
            contentWindowInsets = WindowInsets.safeDrawing,
            bottomBar = {
                NavigationBar(containerColor = MaterialTheme.colorScheme.surface) {
                    PageNav(Page.Camera, page) { page = it }
                    PageNav(Page.Connect, page) { page = it }
                    PageNav(Page.Picture, page) { page = it }
                }
            },
        ) { padding ->
            Box(Modifier.fillMaxSize().padding(padding).padding(horizontal = 16.dp, vertical = 12.dp)) {
                when (page) {
                    Page.Connect -> ConnectPage(state)
                    else -> PicturePage(
                        state = state,
                        onControl = onControl,
                        onCalibrate = {
                            calibrating = true
                            page = Page.Camera
                        },
                    )
                }
            }
        }
    }
}

private fun pageLabel(item: Page): String = when (item) {
    Page.Camera -> "Camera"
    Page.Connect -> "Connect"
    Page.Picture -> "Picture"
}

private fun pageIcon(item: Page, active: Boolean): ImageVector = when (item) {
    Page.Camera -> if (active) Icons.Filled.PhotoCamera else Icons.Outlined.PhotoCamera
    Page.Connect -> if (active) Icons.Filled.Link else Icons.Outlined.Link
    Page.Picture -> if (active) Icons.Filled.Tune else Icons.Outlined.Tune
}

@Composable
private fun RowScope.PageNav(item: Page, selected: Page, onSelect: (Page) -> Unit) {
    val active = item == selected
    NavigationBarItem(
        selected = active,
        onClick = { onSelect(item) },
        label = { Text(pageLabel(item)) },
        colors = NavigationBarItemDefaults.colors(
            selectedIconColor = MaterialTheme.colorScheme.onSurface,
            selectedTextColor = MaterialTheme.colorScheme.onSurface,
            unselectedIconColor = MaterialTheme.colorScheme.onSurfaceVariant,
            unselectedTextColor = MaterialTheme.colorScheme.onSurfaceVariant,
            indicatorColor = MaterialTheme.colorScheme.surfaceContainerHigh,
        ),
        icon = {
            Icon(
                pageIcon(item, active),
                contentDescription = pageLabel(item),
            )
        },
    )
}

@Composable
private fun CameraStage(
    state: StreamUiState,
    onStart: () -> Unit,
    onStop: () -> Unit,
    onControl: (ControlState) -> Unit,
    onPreview: (Preview.SurfaceProvider?) -> Unit,
    calibrating: Boolean,
    onCalibratingChange: (Boolean) -> Unit,
    onPage: (Page) -> Unit,
) {
    val control = state.control
    val lit = state.running && control.facing == "front" && control.torch
    val ink = Color(0xFF1C1C19)
    val view = LocalView.current
    DisposableEffect(lit) {
        val window = view.context.findActivity()?.window
        val controller = window?.let { WindowCompat.getInsetsController(it, view) }
        val lightStatus = controller?.isAppearanceLightStatusBars
        val lightNav = controller?.isAppearanceLightNavigationBars
        controller?.isAppearanceLightStatusBars = lit
        controller?.isAppearanceLightNavigationBars = lit
        onDispose {
            if (lightStatus != null) controller?.isAppearanceLightStatusBars = lightStatus
            if (lightNav != null) controller?.isAppearanceLightNavigationBars = lightNav
        }
    }
    val chromePad = 16.dp
    Column(
        Modifier
            .fillMaxSize()
            .background(if (lit) Color.White else Color.Black)
            .windowInsetsPadding(WindowInsets.safeDrawing)
            .padding(top = chromePad, bottom = chromePad),
    ) {
        Row(
            Modifier.fillMaxWidth().padding(horizontal = 16.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            if (calibrating) {
                OverlayTool(
                    active = true,
                    lit = lit,
                    description = "Done calibrating desk",
                    icon = Icons.Filled.Check,
                    onClick = { onCalibratingChange(false) },
                )
                Text(
                    "Drag the four desk corners",
                    color = if (lit) ink else Color.White,
                    textAlign = TextAlign.Center,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                    modifier = Modifier.weight(1f).padding(horizontal = 10.dp),
                )
                Spacer(Modifier.size(48.dp))
            } else {
                OverlayTool(
                    active = control.torch,
                    lit = lit,
                    description = if (control.torch) {
                        if (control.facing == "front") "Screen light on" else "Flash on"
                    } else {
                        if (control.facing == "front") "Screen light off" else "Flash off"
                    },
                    icon = if (control.torch) Icons.Filled.FlashOn else Icons.Filled.FlashOff,
                    onClick = { onControl(control.copy(torch = !control.torch)) },
                )
                Text(
                    state.status,
                    color = when {
                        lit -> ink
                        state.control.deskFallback && state.control.deskView -> Color(0xFFFFB74D)
                        else -> Color.White
                    },
                    textAlign = TextAlign.Center,
                    maxLines = if (state.control.deskFallback && state.control.deskView) 2 else 1,
                    overflow = TextOverflow.Ellipsis,
                    modifier = Modifier.weight(1f).padding(horizontal = 10.dp),
                )
                OverlayTool(
                    active = control.mirror,
                    lit = lit,
                    description = if (control.mirror) "Mirror on" else "Mirror off",
                    icon = Icons.Filled.Flip,
                    onClick = { onControl(control.copy(mirror = !control.mirror)) },
                )
            }
        }
        if (calibrating) {
            Spacer(Modifier.height(10.dp))
            DeskPresetRow(
                selected = control.deskPreset,
                lit = lit,
                onSelect = { onControl(control.withDeskPreset(it)) },
                modifier = Modifier.fillMaxWidth().padding(horizontal = 16.dp),
            )
        }
        Spacer(Modifier.height(chromePad))
        Box(
            Modifier
                .weight(1f)
                .fillMaxWidth()
                .padding(horizontal = chromePad)
                .clip(RoundedCornerShape(28.dp)),
        ) {
            PreviewCard(
                running = state.running,
                rotation = control.normalizedRotation(),
                mirror = control.mirror,
                facing = control.facing,
                onPreview = onPreview,
                modifier = Modifier.fillMaxSize(),
            )
            if (calibrating || control.deskView) {
                DeskCornerEditor(
                    corners = control.deskCorners(),
                    editable = calibrating,
                    onCornerChange = { index, corner ->
                        onControl(control.withDeskCorner(index, corner))
                    },
                    modifier = Modifier.fillMaxSize(),
                )
            }
            if (!calibrating) {
                if (lit) {
                    LightRing()
                } else {
                    Box(
                        Modifier
                            .fillMaxWidth()
                            .height(120.dp)
                            .align(Alignment.TopCenter)
                            .background(Brush.verticalGradient(listOf(Color.Black.copy(alpha = 0.45f), Color.Transparent))),
                    )
                    Box(
                        Modifier
                            .fillMaxWidth()
                            .height(180.dp)
                            .align(Alignment.BottomCenter)
                            .background(Brush.verticalGradient(listOf(Color.Transparent, Color.Black.copy(alpha = 0.55f)))),
                    )
                }
                Row(
                    Modifier
                        .fillMaxWidth()
                        .align(Alignment.BottomCenter)
                        .padding(start = 28.dp, end = 28.dp, bottom = chromePad),
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    Box(Modifier.weight(1f), contentAlignment = Alignment.Center) {
                        val degrees = control.normalizedRotation()
                        OverlayTool(
                            active = false,
                            lit = lit,
                            description = "Rotation $degrees degrees",
                            onClick = { onControl(control.copy(rotation = (degrees + 90) % 360)) },
                        ) {
                            Text("$degrees°", color = if (lit) ink else Color.White, fontWeight = FontWeight.SemiBold, fontSize = 14.sp)
                        }
                    }
                    Shutter(running = state.running, lit = lit, onClick = { if (state.running) onStop() else onStart() })
                    Box(Modifier.weight(1f), contentAlignment = Alignment.Center) {
                        OverlayTool(
                            active = false,
                            lit = lit,
                            description = "Switch camera",
                            icon = Icons.Filled.Cameraswitch,
                            onClick = {
                                run {
                                    val nextFacing = if (control.facing == "front") "back" else "front"
                                    onControl(
                                        control.copy(
                                            facing = nextFacing,
                                            mirror = nextFacing == "front",
                                        ),
                                    )
                                }
                            },
                        )
                    }
                }
            }
        }
        Spacer(Modifier.height(chromePad))
        if (!calibrating) {
            Row(
                Modifier.fillMaxWidth().padding(horizontal = 8.dp),
                horizontalArrangement = Arrangement.SpaceEvenly,
            ) {
                OverlayPage(Page.Camera, selected = true, lit = lit) {}
                OverlayPage(Page.Connect, selected = false, lit = lit) { onPage(Page.Connect) }
                OverlayPage(Page.Picture, selected = false, lit = lit) { onPage(Page.Picture) }
            }
        } else {
            Text(
                "Corners map to the raw camera frame (TL → TR → BR → BL).",
                color = if (lit) ink.copy(alpha = 0.7f) else Color.White.copy(alpha = 0.7f),
                textAlign = TextAlign.Center,
                fontSize = 13.sp,
                modifier = Modifier.fillMaxWidth().padding(horizontal = 24.dp),
            )
        }
    }
}

@Composable
private fun ConnectPage(state: StreamUiState) {
    val muted = MaterialTheme.colorScheme.onSurfaceVariant
    Column(
        Modifier.fillMaxSize().verticalScroll(rememberScrollState()),
        verticalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        Section("Wi-Fi") {
            Text("Code", color = muted, style = MaterialTheme.typography.labelLarge)
            Text(
                state.pairingCode.ifBlank { "------" },
                style = MaterialTheme.typography.displayMedium,
                fontFamily = FontFamily.Monospace,
                fontWeight = FontWeight.Bold,
                letterSpacing = 2.sp,
            )
            Text(
                when {
                    !state.running -> "Start the camera. Type this code for Wi-Fi. USB skips it."
                    state.clientConnected -> "A computer is receiving this camera."
                    else -> "On the computer, choose Wi-Fi and type this code."
                },
                color = muted,
            )
            Text(state.deviceName.ifBlank { "This phone" }, style = MaterialTheme.typography.titleMedium)
            Text(
                if (state.ip.isBlank()) "No Wi-Fi address yet" else "${state.ip}:${state.port}",
                fontFamily = FontFamily.Monospace,
                color = muted,
            )
        }
        Section("USB") {
            Text(
                if (state.usbConnected) "Cable connected" else "No cable",
                style = MaterialTheme.typography.titleMedium,
            )
            Text(
                if (state.usbConnected) "On the computer, choose USB. That needs USB debugging, not the code."
                else "Plug in a cable and turn on USB debugging. Wi-Fi uses the code above.",
                color = muted,
            )
        }
        Spacer(Modifier.height(8.dp))
    }
}

@Composable
private fun PicturePage(
    state: StreamUiState,
    onControl: (ControlState) -> Unit,
    onCalibrate: () -> Unit,
) {
    val control = state.control
    val muted = MaterialTheme.colorScheme.onSurfaceVariant
    val sliderColors = SliderDefaults.colors(
        thumbColor = MaterialTheme.colorScheme.onSurface,
        activeTrackColor = MaterialTheme.colorScheme.onSurface,
        inactiveTrackColor = MaterialTheme.colorScheme.outline,
    )
    Column(
        Modifier.fillMaxSize().verticalScroll(rememberScrollState()),
        verticalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        Section("Desk View") {
            Row(verticalAlignment = Alignment.CenterVertically, modifier = Modifier.fillMaxWidth()) {
                Text("Desk View", modifier = Modifier.weight(1f))
                Switch(
                    checked = control.deskView,
                    onCheckedChange = { onControl(control.copy(deskView = it)) },
                    colors = SwitchDefaults.colors(
                        checkedThumbColor = MaterialTheme.colorScheme.onPrimary,
                        checkedTrackColor = MaterialTheme.colorScheme.primary,
                        uncheckedThumbColor = MaterialTheme.colorScheme.onSurface,
                        uncheckedTrackColor = MaterialTheme.colorScheme.surfaceContainerHigh,
                    ),
                )
            }
            Text("Placement")
            ChipRow(
                options = listOf(DeskPresets.MONITOR, DeskPresets.STAND, DeskPresets.CUSTOM),
                selected = DeskPresets.normalizePreset(control.deskPreset),
            ) { preset ->
                onControl(control.withDeskPreset(preset))
            }
            Text(
                when (DeskPresets.normalizePreset(control.deskPreset)) {
                    DeskPresets.MONITOR -> "On monitor — wider base for a phone above the bezel."
                    DeskPresets.STAND -> "On stand — look-down trapezoid for a phone on a stand."
                    else -> "Custom — corners you dragged on the camera preview."
                },
                color = muted,
            )
            Text(
                "Calibrate corners",
                color = MaterialTheme.colorScheme.onSurface,
                fontWeight = FontWeight.SemiBold,
                modifier = Modifier
                    .clip(RoundedCornerShape(14.dp))
                    .background(MaterialTheme.colorScheme.surfaceContainerHigh)
                    .clickable(onClick = onCalibrate)
                    .padding(horizontal = 14.dp, vertical = 10.dp)
                    .semantics { contentDescription = "Calibrate desk corners" },
            )
            if (control.deskFallback) {
                Text(
                    "No ultra-wide on this phone. Desk View uses the main lens.",
                    color = muted,
                )
            }
        }
        Section("Lens") {
        Row(verticalAlignment = Alignment.CenterVertically, modifier = Modifier.fillMaxWidth()) {
            Text("Microphone", modifier = Modifier.weight(1f))
            Switch(
                checked = control.mic,
                onCheckedChange = { onControl(control.copy(mic = it)) },
                colors = SwitchDefaults.colors(
                    checkedThumbColor = MaterialTheme.colorScheme.onPrimary,
                    checkedTrackColor = MaterialTheme.colorScheme.primary,
                    uncheckedThumbColor = MaterialTheme.colorScheme.onSurface,
                    uncheckedTrackColor = MaterialTheme.colorScheme.surfaceContainerHigh,
                ),
            )
        }
        Text("Zoom ${"%.1f".format(control.zoom)}")
        Slider(
            value = control.zoom.toFloat(),
            onValueChange = { onControl(control.copy(zoom = it.toDouble())) },
            valueRange = 1f..state.maxZoom.coerceAtLeast(1.1f),
            colors = sliderColors,
        )
        Text("Exposure ${"%.1f".format(control.ev)}")
        Slider(
            value = control.ev.toFloat(),
            onValueChange = { onControl(control.copy(ev = it.toDouble())) },
            valueRange = -2f..2f,
            colors = sliderColors,
        )
        Text("White balance")
        ChipRow(listOf("auto", "daylight", "cloudy", "tungsten", "fluorescent"), control.whiteBalance) {
            onControl(control.copy(whiteBalance = it))
        }
        }
        Section("Stream") {
        Text("Preset")
        ChipRow(listOf("latency", "balanced", "quality"), control.preset) { preset ->
            onControl(control.copy(preset = preset).apply { applyPreset() })
        }
        Text(when (control.preset) {
            "latency" -> "Faster. 480p, 15 fps, newest frame only."
            "quality" -> "Sharper. 1080p, 30 fps, newest frame."
            else -> "Balanced. 720p, 24 fps."
        }, color = MaterialTheme.colorScheme.onSurfaceVariant)
        Text("Resolution")
        ChipRow(listOf("480p", "720p", "1080p"), "${if (control.height >= 1000) 1080 else if (control.height <= 480) 480 else 720}p") {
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
            colors = sliderColors,
        )
        Text("Buffer")
        ChipRow(listOf("latest", "smooth"), control.buffer) { onControl(control.copy(buffer = it)) }
        Text(
            if (control.buffer == "smooth") "Keeps a few frames when Wi-Fi stalls." else "Drops old frames so the picture stays current.",
            color = muted,
        )
        }
        Spacer(Modifier.height(8.dp))
    }
}

@Composable
private fun Section(title: String, content: @Composable androidx.compose.foundation.layout.ColumnScope.() -> Unit) {
    Column(
        Modifier
            .fillMaxWidth()
            .clip(RoundedCornerShape(22.dp))
            .background(MaterialTheme.colorScheme.surface)
            .padding(16.dp),
        verticalArrangement = Arrangement.spacedBy(8.dp),
    ) {
        Text(title, style = MaterialTheme.typography.titleMedium)
        content()
    }
}

@Composable
private fun LightRing() {
    Canvas(Modifier.fillMaxSize()) {
        val top = 210.dp.toPx()
        val bottom = 280.dp.toPx()
        val side = 64.dp.toPx()
        drawRect(
            brush = Brush.verticalGradient(
                listOf(Color.White, Color.White, Color.Transparent),
                startY = 0f,
                endY = top,
            ),
            size = Size(size.width, top),
        )
        drawRect(
            brush = Brush.verticalGradient(
                listOf(Color.Transparent, Color.White, Color.White),
                startY = size.height - bottom,
                endY = size.height,
            ),
            topLeft = Offset(0f, size.height - bottom),
            size = Size(size.width, bottom),
        )
        drawRect(
            brush = Brush.horizontalGradient(
                listOf(Color.White, Color.Transparent),
                startX = 0f,
                endX = side,
            ),
            size = Size(side, size.height),
        )
        drawRect(
            brush = Brush.horizontalGradient(
                listOf(Color.Transparent, Color.White),
                startX = size.width - side,
                endX = size.width,
            ),
            topLeft = Offset(size.width - side, 0f),
            size = Size(side, size.height),
        )
    }
}

@Composable
private fun ScreenBrightness(lit: Boolean) {
    val view = LocalView.current
    DisposableEffect(lit) {
        val window = view.context.findActivity()?.window
        if (lit && window != null) {
            window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
            val attrs = window.attributes
            attrs.screenBrightness = 1f
            window.attributes = attrs
        }
        onDispose {
            if (window != null) {
                window.clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
                val attrs = window.attributes
                attrs.screenBrightness = WindowManager.LayoutParams.BRIGHTNESS_OVERRIDE_NONE
                window.attributes = attrs
            }
        }
    }
}

@Composable
private fun PreviewCard(
    running: Boolean,
    rotation: Int,
    mirror: Boolean,
    facing: String,
    onPreview: (Preview.SurfaceProvider?) -> Unit,
    modifier: Modifier,
) {
    Box(modifier.background(Color.Black), contentAlignment = Alignment.Center) {
        if (!running) {
            Text(
                "Preview starts when the camera is on.",
                color = Color.White,
                textAlign = TextAlign.Center,
                modifier = Modifier.padding(horizontal = 32.dp),
            )
        } else {
            val frontPreviewIsMirrored = facing == "front"
            val matchStream = if (mirror == frontPreviewIsMirrored) 1f else -1f
            Box(Modifier.fillMaxSize().graphicsLayer { scaleX = matchStream }) {
                AndroidView(
                    modifier = Modifier.fillMaxSize().graphicsLayer { rotationZ = rotation.toFloat() },
                    factory = { context ->
                        PreviewView(context).apply {
                            // Fill the preview card so letterboxing is even and controls stay on the picture.
                            scaleType = PreviewView.ScaleType.FILL_CENTER
                            implementationMode = PreviewView.ImplementationMode.COMPATIBLE
                            onPreview(surfaceProvider)
                        }
                    },
                    update = { view -> onPreview(view.surfaceProvider) },
                    onRelease = { onPreview(null) },
                )
            }
        }
    }
}

@Composable
private fun OverlayTool(
    active: Boolean,
    description: String,
    onClick: () -> Unit,
    lit: Boolean = false,
    icon: ImageVector? = null,
    content: (@Composable () -> Unit)? = null,
) {
    val ink = Color(0xFF0A0A0A)
    val fill = when {
        active -> Color.White
        lit -> Color.White
        else -> Color.Black.copy(alpha = 0.45f)
    }
    val stroke = when {
        active -> Color.White
        lit -> ink.copy(alpha = 0.35f)
        else -> Color.White.copy(alpha = 0.85f)
    }
    Box(
        Modifier
            .size(48.dp)
            .clip(CircleShape)
            .background(fill)
            .border(1.5.dp, stroke, CircleShape)
            .clickable(onClick = onClick)
            .semantics { contentDescription = description },
        contentAlignment = Alignment.Center,
    ) {
        if (icon != null) {
            Icon(icon, contentDescription = null, tint = if (active || lit) ink else Color.White)
        } else {
            content?.invoke()
        }
    }
}

@Composable
private fun Shutter(running: Boolean, lit: Boolean, onClick: () -> Unit) {
    val ink = Color(0xFF0A0A0A)
    val onWhite = running && lit
    Box(
        Modifier
            .size(78.dp)
            .clip(CircleShape)
            .background(when {
                onWhite -> Color.White
                running -> Color.Black.copy(alpha = 0.45f)
                else -> Color.White
            })
            .border(2.dp, when {
                onWhite -> ink.copy(alpha = 0.35f)
                running -> Color.White
                else -> Color.White
            }, CircleShape)
            .clickable(onClick = onClick)
            .semantics { contentDescription = if (running) "Stop" else "Start camera" },
        contentAlignment = Alignment.Center,
    ) {
        Text(
            if (running) "Stop" else "Start",
            color = if (running && !lit) Color.White else ink,
            fontWeight = FontWeight.SemiBold,
        )
    }
}

@Composable
private fun OverlayPage(item: Page, selected: Boolean, lit: Boolean, onClick: () -> Unit) {
    val label = pageLabel(item)
    val color = when {
        lit && selected -> Color(0xFF1C1C19)
        lit -> Color(0xFF1C1C19).copy(alpha = 0.55f)
        selected -> Color.White
        else -> Color.White.copy(alpha = 0.62f)
    }
    Column(
        horizontalAlignment = Alignment.CenterHorizontally,
        modifier = Modifier
            .clickable(onClick = onClick)
            .padding(horizontal = 16.dp, vertical = 8.dp)
            .semantics { contentDescription = label },
    ) {
        Icon(pageIcon(item, selected), contentDescription = null, tint = color, modifier = Modifier.size(22.dp))
        Spacer(Modifier.height(4.dp))
        Text(
            label,
            color = color,
            fontWeight = if (selected) FontWeight.SemiBold else FontWeight.Normal,
            fontSize = 12.sp,
        )
    }
}

@Composable
private fun ChipRow(options: List<String>, selected: String, onSelect: (String) -> Unit) {
    Row(Modifier.horizontalScroll(rememberScrollState()), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        options.forEach { option ->
            FilterChip(
                selected = option == selected,
                onClick = { onSelect(option) },
                label = { Text(option) },
                colors = FilterChipDefaults.filterChipColors(
                    selectedContainerColor = MaterialTheme.colorScheme.surfaceContainerHigh,
                    selectedLabelColor = MaterialTheme.colorScheme.onSurface,
                    labelColor = MaterialTheme.colorScheme.onSurfaceVariant,
                ),
            )
        }
    }
}

@Composable
private fun DeskPresetRow(
    selected: String,
    lit: Boolean,
    onSelect: (String) -> Unit,
    modifier: Modifier = Modifier,
) {
    val active = DeskPresets.normalizePreset(selected)
    val labels = listOf(
        DeskPresets.MONITOR to "On monitor",
        DeskPresets.STAND to "On stand",
        DeskPresets.CUSTOM to "Custom",
    )
    Row(
        modifier.horizontalScroll(rememberScrollState()),
        horizontalArrangement = Arrangement.spacedBy(8.dp),
    ) {
        labels.forEach { (value, label) ->
            val on = value == active
            Text(
                label,
                color = when {
                    lit && on -> Color(0xFF1C1C19)
                    lit -> Color(0xFF1C1C19).copy(alpha = 0.65f)
                    on -> Color.Black
                    else -> Color.White
                },
                fontWeight = if (on) FontWeight.SemiBold else FontWeight.Normal,
                fontSize = 13.sp,
                modifier = Modifier
                    .clip(RoundedCornerShape(14.dp))
                    .background(
                        when {
                            lit && on -> Color.White
                            lit -> Color.White.copy(alpha = 0.55f)
                            on -> Color.White
                            else -> Color.White.copy(alpha = 0.18f)
                        },
                    )
                    .clickable { onSelect(value) }
                    .padding(horizontal = 12.dp, vertical = 8.dp)
                    .semantics { contentDescription = label },
            )
        }
    }
}

@Composable
private fun DeskCornerEditor(
    corners: List<DeskCorner>,
    editable: Boolean,
    onCornerChange: (Int, DeskCorner) -> Unit,
    modifier: Modifier = Modifier,
) {
    val density = LocalDensity.current
    val hitRadius = with(density) { 36.dp.toPx() }
    var dragIndex by remember { mutableIntStateOf(-1) }
    val cornersState = rememberUpdatedState(corners)
    val onCornerChangeState = rememberUpdatedState(onCornerChange)
    val stroke = Color(0xFFFFF4D6)
    val handle = Color(0xFFFFF4D6)
    Box(
        modifier
            .semantics { contentDescription = if (editable) "Desk corner editor" else "Desk corners" }
            .then(
                if (editable) {
                    Modifier.pointerInput(hitRadius) {
                        detectDragGestures(
                            onDragStart = { offset ->
                                dragIndex = nearestCornerIndex(
                                    touchX = offset.x,
                                    touchY = offset.y,
                                    width = size.width.toFloat(),
                                    height = size.height.toFloat(),
                                    corners = cornersState.value,
                                    hitRadiusPx = hitRadius,
                                ) ?: -1
                            },
                            onDragCancel = { dragIndex = -1 },
                            onDragEnd = { dragIndex = -1 },
                            onDrag = { change, _ ->
                                val index = dragIndex
                                if (index < 0) return@detectDragGestures
                                change.consume()
                                val width = size.width.toFloat().coerceAtLeast(1f)
                                val height = size.height.toFloat().coerceAtLeast(1f)
                                onCornerChangeState.value(
                                    index,
                                    DeskCorner(
                                        (change.position.x / width).toDouble(),
                                        (change.position.y / height).toDouble(),
                                    ),
                                )
                            },
                        )
                    }
                } else {
                    Modifier
                },
            ),
    ) {
        Canvas(Modifier.fillMaxSize()) {
            if (corners.size != 4) return@Canvas
            val points = corners.map {
                Offset(it.x.toFloat() * size.width, it.y.toFloat() * size.height)
            }
            val path = Path().apply {
                moveTo(points[0].x, points[0].y)
                lineTo(points[1].x, points[1].y)
                lineTo(points[2].x, points[2].y)
                lineTo(points[3].x, points[3].y)
                close()
            }
            drawPath(
                path = path,
                color = stroke.copy(alpha = if (editable) 0.9f else 0.55f),
                style = Stroke(width = if (editable) 3.dp.toPx() else 2.dp.toPx()),
            )
            points.forEachIndexed { index, point ->
                val radius = if (editable) 11.dp.toPx() else 7.dp.toPx()
                drawCircle(color = Color.Black.copy(alpha = 0.35f), radius = radius + 2.dp.toPx(), center = point)
                drawCircle(
                    color = if (index == dragIndex) Color.White else handle,
                    radius = radius,
                    center = point,
                )
            }
        }
    }
}

private fun Context.findActivity(): Activity? {
    var current = this
    while (current is ContextWrapper) {
        if (current is Activity) return current
        current = current.baseContext
    }
    return null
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
