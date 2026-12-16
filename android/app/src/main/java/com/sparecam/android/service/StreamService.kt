@file:OptIn(
    androidx.camera.camera2.interop.ExperimentalCamera2Interop::class,
    androidx.camera.core.ExperimentalGetImage::class,
)

package com.sparecam.android.service

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.Service
import android.content.Intent
import android.content.pm.ServiceInfo
import android.hardware.camera2.CameraCharacteristics
import android.hardware.camera2.CameraManager
import android.hardware.camera2.CaptureRequest
import android.os.BatteryManager
import android.os.Binder
import android.os.Build
import android.os.Handler
import android.os.IBinder
import android.os.Looper
import android.os.PowerManager
import android.provider.Settings
import android.util.Log
import android.util.Range
import android.util.Size
import androidx.camera.camera2.interop.Camera2CameraControl
import androidx.camera.camera2.interop.Camera2Interop
import androidx.camera.camera2.interop.CaptureRequestOptions
import androidx.camera.core.Camera
import androidx.camera.core.CameraSelector
import androidx.camera.core.ImageAnalysis
import androidx.camera.core.Preview
import androidx.camera.core.resolutionselector.ResolutionSelector
import androidx.camera.core.resolutionselector.ResolutionStrategy
import androidx.camera.lifecycle.ProcessCameraProvider
import androidx.core.app.NotificationCompat
import androidx.core.content.ContextCompat
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleOwner
import androidx.lifecycle.LifecycleRegistry
import com.sparecam.android.R
import com.sparecam.android.camera.DeskViewLens
import com.sparecam.android.camera.DeskWarp
import com.sparecam.android.camera.DeskWarpGles
import com.sparecam.android.camera.Yuv
import com.sparecam.android.desk.DeskCalibrationStore
import com.sparecam.android.desk.withDeskCalibration
import com.sparecam.android.protocol.ControlState
import com.sparecam.android.protocol.FrameCodec
import com.sparecam.android.protocol.StreamMessage
import java.io.BufferedInputStream
import java.io.BufferedOutputStream
import java.net.DatagramPacket
import java.net.DatagramSocket
import java.net.Inet4Address
import java.net.InetAddress
import java.net.NetworkInterface
import java.net.ServerSocket
import java.net.Socket
import java.security.SecureRandom
import java.util.Locale
import java.util.concurrent.ArrayBlockingQueue
import java.util.concurrent.Executors
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicLong
import java.util.concurrent.atomic.AtomicReference
import kotlin.math.roundToInt
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.update

data class StreamUiState(
    val running: Boolean = false,
    val deviceName: String = "",
    val ip: String = "",
    val port: Int = 4747,
    val pairingCode: String = "",
    val usbConnected: Boolean = false,
    val clientConnected: Boolean = false,
    val status: String = "Camera is off",
    val control: ControlState = ControlState(),
    val maxZoom: Float = 8f,
)

class StreamService : Service() {
    inner class LocalBinder : Binder() {
        val service: StreamService get() = this@StreamService
    }

    private val binder = LocalBinder()
    private val main = Handler(Looper.getMainLooper())
    private val lifecycleOwner = ServiceLifecycleOwner()
    private val running = AtomicBoolean(false)
    private val clientConnected = AtomicBoolean(false)
    private val lastRxMs = AtomicLong(0)
    private val latestFrame = AtomicReference<PendingFrame?>(null)
    private val smoothQueue = ArrayBlockingQueue<PendingFrame>(3)
    private val writeLock = Any()
    private val sendLock = Object()
    private val encodeLock = Object()
    private var encodeJob: EncodeJob? = null
    private val analysisExecutor = Executors.newSingleThreadExecutor()
    private val random = SecureRandom()
    private val deskStore by lazy { DeskCalibrationStore(this) }

    private val _state = MutableStateFlow(StreamUiState())
    val state: StateFlow<StreamUiState> = _state

    @Volatile var surfaceProvider: Preview.SurfaceProvider? = null
        set(value) {
            if (field === value) return
            field = value
            if (running.get()) main.post { bindCamera() }
        }

    private var serverSocket: ServerSocket? = null
    private var clientSocket: Socket? = null
    private var clientOut: BufferedOutputStream? = null
    private var wakeLock: PowerManager.WakeLock? = null
    private var camera: Camera? = null
    private var provider: ProcessCameraProvider? = null
    private var acceptThread: Thread? = null
    private var beaconThread: Thread? = null
    private var senderThread: Thread? = null
    private var encoderThread: Thread? = null
    private var watchdogThread: Thread? = null
    private var audioThread: Thread? = null

    override fun onBind(intent: Intent?): IBinder {
        publishIdleIdentity()
        return binder
    }

    override fun onCreate() {
        super.onCreate()
        lifecycleOwner.start()
        publishIdleIdentity()
    }

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        when (intent?.action) {
            ACTION_START -> startStreaming()
            ACTION_STOP -> stopStreaming()
        }
        return START_NOT_STICKY
    }

    override fun onDestroy() {
        stopStreaming()
        lifecycleOwner.destroy()
        analysisExecutor.shutdownNow()
        super.onDestroy()
    }

    fun startStreaming() {
        if (!running.compareAndSet(false, true)) return
        val code = String.format(Locale.US, "%06d", random.nextInt(1_000_000))
        _state.value = _state.value.copy(
            running = true,
            pairingCode = code,
            deviceName = deviceName(),
            ip = localIpv4(),
            usbConnected = usbPlugged(),
            status = "Waiting for a computer",
            clientConnected = false,
        )
        try {
            enterForeground()
        } catch (error: Exception) {
            running.set(false)
            _state.value = _state.value.copy(running = false, status = error.message ?: "Could not start")
            return
        }
        acquireWakeLock()
        lifecycleOwner.resume()
        val server = try {
            ServerSocket(4747, 1, InetAddress.getByName("0.0.0.0"))
        } catch (error: Exception) {
            running.set(false)
            releaseWakeLock()
            stopForeground(STOP_FOREGROUND_REMOVE)
            _state.value = _state.value.copy(running = false, status = error.message ?: "Port 4747 is in use")
            return
        }
        serverSocket = server
        acceptThread = Thread({ acceptLoop(server) }, "sparecam-accept").also { it.start() }
        beaconThread = Thread({ beaconLoop() }, "sparecam-beacon").also { it.start() }
        senderThread = Thread({ senderLoop() }, "sparecam-send").also { it.start() }
        encoderThread = Thread({ encoderLoop() }, "sparecam-jpeg").also { it.start() }
        watchdogThread = Thread({ watchdogLoop() }, "sparecam-watch").also { it.start() }
        main.post { bindCamera() }
        restartAudio()
    }

    fun stopStreaming() {
        if (!running.compareAndSet(true, false)) return
        clientConnected.set(false)
        closeClient()
        try {
            serverSocket?.close()
        } catch (_: Exception) {
        }
        serverSocket = null
        synchronized(sendLock) { sendLock.notifyAll() }
        synchronized(encodeLock) { encodeLock.notifyAll() }
        main.post {
            provider?.unbindAll()
            camera = null
        }
        stopAudio()
        releaseWakeLock()
        stopForeground(STOP_FOREGROUND_REMOVE)
        _state.value = _state.value.copy(
            running = false,
            clientConnected = false,
            status = "Camera is off",
            pairingCode = "",
        )
    }

    fun updateControl(next: ControlState, fromNetwork: Boolean) {
        val previous = _state.value.control
        // Phone owns deskFallback; clear it when Desk View turns off, else keep until rebind.
        val merged = next.copy(
            deskFallback = if (next.deskView) previous.deskFallback else false,
        )
        val changedCapture = previous.facing != merged.facing ||
            previous.width != merged.width ||
            previous.height != merged.height ||
            previous.fps != merged.fps ||
            previous.deskView != merged.deskView
        val deskChanged = previous.deskPreset != merged.deskPreset ||
            previous.deskX0 != merged.deskX0 || previous.deskY0 != merged.deskY0 ||
            previous.deskX1 != merged.deskX1 || previous.deskY1 != merged.deskY1 ||
            previous.deskX2 != merged.deskX2 || previous.deskY2 != merged.deskY2 ||
            previous.deskX3 != merged.deskX3 || previous.deskY3 != merged.deskY3 ||
            previous.deskView != merged.deskView
        _state.update { it.copy(control = merged.copy()) }
        if (deskChanged) {
            deskStore.saveFrom(merged)
        }
        if (changedCapture && running.get()) {
            main.post { bindCamera() }
        } else {
            main.post { applyLiveControls() }
        }
        if (previous.mic != merged.mic) restartAudio()
        if (!fromNetwork && clientConnected.get()) {
            writeFrame(FrameCodec.encodeControl(merged))
        }
    }

    private fun acceptLoop(server: ServerSocket) {
        while (running.get()) {
            val socket = try {
                server.accept()
            } catch (_: Exception) {
                break
            }
            if (!running.get()) {
                socket.close()
                break
            }
            Thread({ handleClient(socket) }, "sparecam-client").start()
        }
    }

    private fun handleClient(socket: Socket) {
        if (!clientConnected.compareAndSet(false, true)) {
            try {
                val out = BufferedOutputStream(socket.getOutputStream())
                out.write(FrameCodec.encodePairReject("busy"))
                out.flush()
            } catch (_: Exception) {
            }
            socket.close()
            return
        }
        socket.tcpNoDelay = true
        socket.soTimeout = 0
        clientSocket = socket
        val input = BufferedInputStream(socket.getInputStream())
        val output = BufferedOutputStream(socket.getOutputStream())
        clientOut = output
        lastRxMs.set(System.currentTimeMillis())
        try {
            val hello = readMessage(input) as? StreamMessage.Hello
            val pairing = hello?.fields?.get("pairing")?.asString()
            val role = hello?.fields?.get("role")?.asString()
            val fromUsb = socket.inetAddress?.isLoopbackAddress == true
            val codeOk = pairing == _state.value.pairingCode
            if (role != "desktop" || (!fromUsb && !codeOk)) {
                writeFrame(FrameCodec.encodePairReject("bad-code"))
                return
            }
            val control = _state.value.control
            writeFrame(
                FrameCodec.encodeHelloPhone(
                    name = _state.value.deviceName.ifBlank { deviceName() },
                    width = control.width,
                    height = control.height,
                    fps = control.fps,
                    audio = control.mic,
                ),
            )
            writeFrame(FrameCodec.encodeControl(control))
            _state.value = _state.value.copy(clientConnected = true, status = "Computer connected")
            while (running.get() && clientConnected.get()) {
                val message = try {
                    readMessage(input)
                } catch (error: Exception) {
                    Log.e("SpareCam", "read ended: ${error.javaClass.simpleName}: ${error.message}")
                    break
                }
                when (message) {
                    is StreamMessage.Control -> {
                        lastRxMs.set(System.currentTimeMillis())
                        try {
                            val next = ControlState.fromJson(message.fields)
                            main.post { updateControl(next, fromNetwork = true) }
                        } catch (_: Exception) {
                        }
                    }
                    is StreamMessage.Ping -> {
                        lastRxMs.set(System.currentTimeMillis())
                        writeFrame(FrameCodec.encodePong())
                    }
                    is StreamMessage.Pong -> lastRxMs.set(System.currentTimeMillis())
                    else -> Unit
                }
            }
        } catch (error: Exception) {
            Log.e("SpareCam", "client ended: ${error.javaClass.simpleName}: ${error.message}")
        } finally {
            clientConnected.set(false)
            closeClient()
            if (running.get()) {
                // ponytail: accept loop already re-listens; desktop owns reconnect backoff.
                _state.value = _state.value.copy(clientConnected = false, status = "Waiting for a computer")
            }
        }
    }

    private fun senderLoop() {
        var lastPing = System.currentTimeMillis()
        while (running.get()) {
            val frame = nextFrame()
            if (!running.get()) break
            if (frame != null && clientConnected.get()) {
                writeFrame(FrameCodec.encodeVideo(frame.ptsUs, frame.width, frame.height, frame.jpeg))
            }
            val now = System.currentTimeMillis()
            if (clientConnected.get() && now - lastPing > 2000) {
                writeFrame(FrameCodec.encodePing())
                lastPing = now
            }
        }
    }

    private fun nextFrame(): PendingFrame? {
        val smooth = _state.value.control.buffer == "smooth"
        if (smooth) {
            return smoothQueue.poll(200, java.util.concurrent.TimeUnit.MILLISECONDS)
        }
        synchronized(sendLock) {
            val existing = latestFrame.getAndSet(null)
            if (existing != null) return existing
            sendLock.wait(200)
            return latestFrame.getAndSet(null)
        }
    }

    private fun watchdogLoop() {
        while (running.get()) {
            Thread.sleep(1000)
            if (!running.get()) break
            _state.update { it.copy(ip = localIpv4(), usbConnected = usbPlugged(), deviceName = deviceName()) }
            if (clientConnected.get() && System.currentTimeMillis() - lastRxMs.get() > 6000) {
                Log.e("SpareCam", "watchdog: no desktop traffic for ${System.currentTimeMillis() - lastRxMs.get()} ms")
                closeClient()
            }
        }
    }

    private fun beaconLoop() {
        val socket = DatagramSocket()
        socket.broadcast = true
        try {
            while (running.get()) {
                val payload = FrameCodec.encodeBeacon(
                    name = _state.value.deviceName.ifBlank { deviceName() },
                    port = 4747,
                    id = _state.value.pairingCode.ifBlank { "sparecam" },
                )
                sendBeacon(socket, payload)
                Thread.sleep(1000)
            }
        } catch (_: Exception) {
        } finally {
            socket.close()
        }
    }

    private fun sendBeacon(socket: DatagramSocket, payload: ByteArray) {
        val targets = mutableListOf(InetAddress.getByName("255.255.255.255"))
        val interfaces = NetworkInterface.getNetworkInterfaces() ?: return
        for (intf in interfaces) {
            if (!intf.isUp || intf.isLoopback) continue
            intf.interfaceAddresses.mapNotNull { it.broadcast }.forEach { targets += it }
        }
        for (target in targets.distinct()) {
            try {
                socket.send(DatagramPacket(payload, payload.size, target, 4748))
            } catch (_: Exception) {
            }
        }
    }

    private fun bindCamera() {
        if (!running.get()) return
        val future = ProcessCameraProvider.getInstance(this)
        future.addListener({
            if (!running.get()) return@addListener
            val cameraProvider = future.get()
            provider = cameraProvider
            cameraProvider.unbindAll()
            val control = _state.value.control
            val deskSelection = resolveDeskViewSelector(control)
            val selector = deskSelection.selector
            val useFrontFps = !control.deskView && control.facing == "front"
            val resolution = ResolutionSelector.Builder()
                .setResolutionStrategy(
                    ResolutionStrategy(
                        Size(control.width, control.height),
                        ResolutionStrategy.FALLBACK_RULE_CLOSEST_HIGHER_THEN_LOWER,
                    ),
                )
                .build()
            val analysisBuilder = ImageAnalysis.Builder()
                .setResolutionSelector(resolution)
                .setBackpressureStrategy(ImageAnalysis.STRATEGY_KEEP_ONLY_LATEST)
                .setOutputImageFormat(ImageAnalysis.OUTPUT_IMAGE_FORMAT_YUV_420_888)
            try {
                Camera2Interop.Extender(analysisBuilder).setCaptureRequestOption(
                    CaptureRequest.CONTROL_AE_TARGET_FPS_RANGE,
                    fpsRange(useFrontFps, control.fps),
                )
            } catch (_: Exception) {
            }
            val analysis = analysisBuilder.build()
            analysis.setAnalyzer(analysisExecutor, ::onImage)
            val previewSurface = surfaceProvider
            val preview = if (previewSurface == null) {
                null
            } else {
                Preview.Builder().setResolutionSelector(resolution).build().also {
                    it.setSurfaceProvider(previewSurface)
                }
            }
            try {
                var usedFallback = deskSelection.fallback
                camera = try {
                    bindUseCase(cameraProvider, selector, preview, analysis)
                } catch (bindError: Exception) {
                    if (!control.deskView || deskSelection.fallback) throw bindError
                    // UW id rejected by CameraX — fall back to main rear and warn.
                    usedFallback = true
                    bindUseCase(cameraProvider, CameraSelector.DEFAULT_BACK_CAMERA, preview, analysis)
                }
                publishDeskFallback(control.deskView && usedFallback)
                applyLiveControls()
                _state.value = _state.value.copy(
                    maxZoom = camera?.cameraInfo?.zoomState?.value?.maxZoomRatio ?: 8f,
                    status = deskViewStatus(control.deskView, _state.value.control.deskFallback),
                )
            } catch (error: Exception) {
                _state.value = _state.value.copy(status = error.message ?: "Camera failed to start")
            }
        }, ContextCompat.getMainExecutor(this))
    }

    private fun bindUseCase(
        cameraProvider: ProcessCameraProvider,
        selector: CameraSelector,
        preview: Preview?,
        analysis: ImageAnalysis,
    ): Camera = if (preview == null) {
        cameraProvider.bindToLifecycle(lifecycleOwner, selector, analysis)
    } else {
        cameraProvider.bindToLifecycle(lifecycleOwner, selector, preview, analysis)
    }

    private data class DeskViewSelection(
        val selector: CameraSelector,
        val fallback: Boolean,
    )

    private fun resolveDeskViewSelector(control: ControlState): DeskViewSelection {
        if (!control.deskView) {
            val selector = if (control.facing == "front") {
                CameraSelector.DEFAULT_FRONT_CAMERA
            } else {
                CameraSelector.DEFAULT_BACK_CAMERA
            }
            return DeskViewSelection(selector, fallback = false)
        }
        val manager = getSystemService(CameraManager::class.java)
        val ultraWideId = manager?.let { DeskViewLens.pickUltraWideId(DeskViewLens.listRearLenses(it)) }
        return if (ultraWideId != null) {
            DeskViewSelection(DeskViewLens.selectorForCameraId(ultraWideId), fallback = false)
        } else {
            DeskViewSelection(CameraSelector.DEFAULT_BACK_CAMERA, fallback = true)
        }
    }

    private fun publishDeskFallback(fallback: Boolean) {
        val current = _state.value.control
        if (current.deskFallback == fallback) return
        val updated = current.copy(deskFallback = fallback)
        _state.update { it.copy(control = updated) }
        if (clientConnected.get()) {
            writeFrame(FrameCodec.encodeControl(updated))
        }
    }

    private fun deskViewStatus(deskView: Boolean, deskFallback: Boolean): String = when {
        deskView && deskFallback -> "Desk View: no ultra-wide — using main camera"
        clientConnected.get() -> "Computer connected"
        else -> "Waiting for a computer"
    }

    private fun fpsRange(front: Boolean, fps: Int): Range<Int> {
        val fallback = Range(fps, fps)
        val manager = getSystemService(CameraManager::class.java) ?: return fallback
        val facing = if (front) CameraCharacteristics.LENS_FACING_FRONT else CameraCharacteristics.LENS_FACING_BACK
        val ranges = manager.cameraIdList.firstNotNullOfOrNull { id ->
            val chars = manager.getCameraCharacteristics(id)
            if (chars.get(CameraCharacteristics.LENS_FACING) != facing) {
                null
            } else {
                chars.get(CameraCharacteristics.CONTROL_AE_AVAILABLE_TARGET_FPS_RANGES)?.toList()
            }
        } ?: return fallback
        val fixed = ranges.filter { it.lower == it.upper && it.upper >= fps }.minByOrNull { it.lower }
        if (fixed != null) return fixed
        return ranges.filter { it.upper >= fps }.maxByOrNull { it.lower } ?: fallback
    }

    private fun onImage(image: androidx.camera.core.ImageProxy) {
        try {
            val control = _state.value.control
            val now = System.nanoTime()
            val minDelta = 1_000_000_000L / control.fps.coerceAtLeast(1)
            if (now - lastFrameNs < minDelta) return
            lastFrameNs = now
            val media = image.image ?: return
            val rotation = (image.imageInfo.rotationDegrees + control.normalizedRotation()) % 360
            val job = EncodeJob(
                nv21 = Yuv.yuv420ToNv21(media),
                width = media.width,
                height = media.height,
                rotation = rotation,
                quality = control.jpegQuality,
                mirror = control.mirror,
                deskView = control.deskView,
                deskCorners = DeskWarp.Corners(
                    x0 = control.deskX0,
                    y0 = control.deskY0,
                    x1 = control.deskX1,
                    y1 = control.deskY1,
                    x2 = control.deskX2,
                    y2 = control.deskY2,
                    x3 = control.deskX3,
                    y3 = control.deskY3,
                ),
                smooth = control.buffer == "smooth",
                ptsUs = System.currentTimeMillis() * 1000,
            )
            synchronized(encodeLock) {
                encodeJob = job
                encodeLock.notifyAll()
            }
        } catch (_: Exception) {
        } finally {
            image.close()
        }
    }

    // ponytail: one encoder, newest frame only. A slow 1080p jpeg must not stall the camera.
    private fun encoderLoop() {
        try {
            while (true) {
                val job = synchronized(encodeLock) {
                    while (running.get() && encodeJob == null) {
                        encodeLock.wait(200)
                    }
                    if (!running.get()) return
                    val next = encodeJob
                    encodeJob = null
                    next
                } ?: continue
                try {
                    val framed = if (job.deskView) {
                        DeskWarpGles.warp(job.nv21, job.width, job.height, job.deskCorners)
                    } else {
                        Yuv.Rotated(job.nv21, job.width, job.height)
                    }
                    val (jpeg, width, height) = Yuv.nv21ToJpeg(
                        framed.bytes,
                        framed.width,
                        framed.height,
                        job.rotation,
                        job.quality,
                        job.mirror,
                    )
                    val pending = PendingFrame(job.ptsUs, width, height, jpeg)
                    if (job.smooth) {
                        if (!smoothQueue.offer(pending)) {
                            smoothQueue.poll()
                            smoothQueue.offer(pending)
                        }
                    } else {
                        latestFrame.set(pending)
                        synchronized(sendLock) { sendLock.notifyAll() }
                    }
                } catch (_: Exception) {
                }
            }
        } finally {
            // EGL context is bound to this thread — tear it down here, not from stopStreaming.
            try {
                DeskWarpGles.release()
            } catch (_: Exception) {
            }
        }
    }

    @Volatile private var lastFrameNs = 0L

    private fun applyLiveControls() {
        val active = camera ?: return
        val control = _state.value.control
        val zoom = active.cameraInfo.zoomState.value
        val max = zoom?.maxZoomRatio ?: 8f
        val min = zoom?.minZoomRatio ?: 1f
        active.cameraControl.setZoomRatio(control.zoom.toFloat().coerceIn(min, max))
        val led = control.facing == "back" && control.torch
        if (active.cameraInfo.hasFlashUnit()) {
            active.cameraControl.enableTorch(led)
        }
        val exposure = active.cameraInfo.exposureState
        val step = exposure.exposureCompensationStep.toFloat()
        if (step > 0f) {
            val index = (control.ev / step).roundToInt().coerceIn(
                exposure.exposureCompensationRange.lower,
                exposure.exposureCompensationRange.upper,
            )
            active.cameraControl.setExposureCompensationIndex(index)
        }
        val mode = when (control.whiteBalance) {
            "daylight" -> CaptureRequest.CONTROL_AWB_MODE_DAYLIGHT
            "cloudy" -> CaptureRequest.CONTROL_AWB_MODE_CLOUDY_DAYLIGHT
            "tungsten" -> CaptureRequest.CONTROL_AWB_MODE_INCANDESCENT
            "fluorescent" -> CaptureRequest.CONTROL_AWB_MODE_FLUORESCENT
            else -> CaptureRequest.CONTROL_AWB_MODE_AUTO
        }
        Camera2CameraControl.from(active.cameraControl).captureRequestOptions =
            CaptureRequestOptions.Builder()
                .setCaptureRequestOption(CaptureRequest.CONTROL_AWB_MODE, mode)
                .build()
        _state.value = _state.value.copy(maxZoom = max)
    }

    private fun restartAudio() {
        stopAudio()
        if (!running.get() || !_state.value.control.mic) return
        val thread = Thread({ audioLoop() }, "sparecam-audio")
        audioThread = thread
        thread.start()
    }

    private fun stopAudio() {
        audioThread?.interrupt()
        audioThread = null
    }

    private fun audioLoop() {
        val min = android.media.AudioRecord.getMinBufferSize(
            48000,
            android.media.AudioFormat.CHANNEL_IN_MONO,
            android.media.AudioFormat.ENCODING_PCM_16BIT,
        )
        if (min <= 0) return
        val record = android.media.AudioRecord(
            android.media.MediaRecorder.AudioSource.MIC,
            48000,
            android.media.AudioFormat.CHANNEL_IN_MONO,
            android.media.AudioFormat.ENCODING_PCM_16BIT,
            min * 2,
        )
        if (record.state != android.media.AudioRecord.STATE_INITIALIZED) {
            record.release()
            return
        }
        val buffer = ByteArray(1920)
        try {
            record.startRecording()
            while (running.get() && _state.value.control.mic && !Thread.currentThread().isInterrupted) {
                val read = record.read(buffer, 0, buffer.size)
                if (read > 0 && clientConnected.get()) {
                    val pcm = if (read == buffer.size) buffer else buffer.copyOf(read)
                    writeFrame(FrameCodec.encodeAudio(System.currentTimeMillis() * 1000, 48000, 1, pcm))
                }
            }
        } catch (_: Exception) {
        } finally {
            try {
                record.stop()
            } catch (_: Exception) {
            }
            record.release()
        }
    }

    private val socketWriter = Executors.newSingleThreadExecutor()

    private fun writeFrame(bytes: ByteArray) {
        if (Looper.myLooper() == Looper.getMainLooper()) {
            socketWriter.execute { writeFrame(bytes) }
            return
        }
        val output = clientOut ?: return
        synchronized(writeLock) {
            val current = clientOut ?: return@synchronized
            try {
                current.write(bytes)
                current.flush()
            } catch (error: Exception) {
                Log.e("SpareCam", "writeFrame: ${error.javaClass.simpleName}: ${error.message}")
                closeClient()
            }
        }
    }

    private fun closeClient() {
        clientConnected.set(false)
        try {
            clientSocket?.close()
        } catch (_: Exception) {
        }
        clientSocket = null
        clientOut = null
    }

    private fun readMessage(input: BufferedInputStream): StreamMessage {
        val header = readExact(input, 4)
        val length = java.nio.ByteBuffer.wrap(header).order(java.nio.ByteOrder.LITTLE_ENDIAN).int
        if (length < 1 || length > FrameCodec.MAX_BODY) error("bad length")
        val body = readExact(input, length)
        val framed = ByteArray(4 + length)
        header.copyInto(framed)
        body.copyInto(framed, 4)
        return FrameCodec.decodeAll(framed).single()
    }

    private fun readExact(input: BufferedInputStream, size: Int): ByteArray {
        val buffer = ByteArray(size)
        var offset = 0
        while (offset < size) {
            val read = input.read(buffer, offset, size - offset)
            if (read < 0) error("closed")
            offset += read
        }
        return buffer
    }

    private fun publishIdleIdentity() {
        val restored = deskStore.load()?.let { calibration ->
            _state.value.control.withDeskCalibration(calibration)
        } ?: _state.value.control
        _state.value = _state.value.copy(
            deviceName = deviceName(),
            ip = localIpv4(),
            usbConnected = usbPlugged(),
            control = restored,
        )
    }

    private fun deviceName(): String {
        val stored = if (Build.VERSION.SDK_INT >= 25) {
            Settings.Global.getString(contentResolver, Settings.Global.DEVICE_NAME)
        } else {
            Settings.Global.getString(contentResolver, "device_name")
        }
        return stored?.takeIf { it.isNotBlank() } ?: Build.MODEL ?: "Android"
    }

    private fun usbPlugged(): Boolean {
        val battery = registerReceiver(null, android.content.IntentFilter(Intent.ACTION_BATTERY_CHANGED))
        val plugged = battery?.getIntExtra(BatteryManager.EXTRA_PLUGGED, 0) ?: 0
        val cable = BatteryManager.BATTERY_PLUGGED_USB or BatteryManager.BATTERY_PLUGGED_AC
        return (plugged and cable) != 0
    }

    private fun localIpv4(): String {
        val interfaces = NetworkInterface.getNetworkInterfaces() ?: return ""
        var fallback = ""
        for (intf in interfaces) {
            if (!intf.isUp || intf.isLoopback) continue
            for (addr in intf.inetAddresses) {
                if (addr is Inet4Address && !addr.isLoopbackAddress) {
                    val host = addr.hostAddress ?: continue
                    if (addr.isSiteLocalAddress) return host
                    fallback = host
                }
            }
        }
        return fallback
    }

    private fun notification(): Notification {
        if (Build.VERSION.SDK_INT >= 26) {
            val channel = NotificationChannel(CHANNEL_ID, "SpareCam", NotificationManager.IMPORTANCE_LOW)
            getSystemService(NotificationManager::class.java).createNotificationChannel(channel)
        }
        return NotificationCompat.Builder(this, CHANNEL_ID)
            .setContentTitle("SpareCam is live")
            .setContentText("Your phone camera is ready for the computer")
            .setSmallIcon(R.drawable.ic_stat_sparecam)
            .setOngoing(true)
            .build()
    }

    private fun enterForeground() {
        val notice = notification()
        if (Build.VERSION.SDK_INT >= 30) {
            startForeground(
                NOTIFICATION_ID,
                notice,
                ServiceInfo.FOREGROUND_SERVICE_TYPE_CAMERA or ServiceInfo.FOREGROUND_SERVICE_TYPE_MICROPHONE,
            )
        } else {
            startForeground(NOTIFICATION_ID, notice)
        }
    }

    private fun acquireWakeLock() {
        val power = getSystemService(POWER_SERVICE) as PowerManager
        val lock = power.newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "sparecam:stream")
        lock.setReferenceCounted(false)
        lock.acquire()
        wakeLock = lock
    }

    private fun releaseWakeLock() {
        try {
            wakeLock?.release()
        } catch (_: Exception) {
        }
        wakeLock = null
    }

    private data class PendingFrame(val ptsUs: Long, val width: Int, val height: Int, val jpeg: ByteArray)

    private data class EncodeJob(
        val nv21: ByteArray,
        val width: Int,
        val height: Int,
        val rotation: Int,
        val quality: Int,
        val mirror: Boolean,
        val deskView: Boolean,
        val deskCorners: DeskWarp.Corners,
        val smooth: Boolean,
        val ptsUs: Long,
    )

    private class ServiceLifecycleOwner : LifecycleOwner {
        private val registry = LifecycleRegistry(this)
        override val lifecycle: Lifecycle get() = registry
        fun start() { registry.currentState = Lifecycle.State.CREATED }
        fun resume() { registry.currentState = Lifecycle.State.RESUMED }
        fun destroy() { registry.currentState = Lifecycle.State.DESTROYED }
    }

    companion object {
        const val ACTION_START = "com.sparecam.android.START"
        const val ACTION_STOP = "com.sparecam.android.STOP"
        private const val CHANNEL_ID = "sparecam"
        private const val NOTIFICATION_ID = 4747
    }
}
