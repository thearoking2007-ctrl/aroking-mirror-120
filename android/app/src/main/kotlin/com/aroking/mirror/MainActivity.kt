package com.aroking.mirror

import android.app.Activity
import android.content.Intent
import android.media.projection.MediaProjectionManager
import android.os.Bundle
import android.view.View
import android.widget.ArrayAdapter
import android.widget.Toast
import androidx.activity.result.contract.ActivityResultContracts
import androidx.activity.viewModels
import androidx.appcompat.app.AppCompatActivity
import androidx.core.view.WindowCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.view.WindowInsetsControllerCompat
import androidx.lifecycle.lifecycleScope
import androidx.lifecycle.repeatOnLifecycle
import com.aroking.mirror.databinding.ActivityMainBinding
import com.aroking.mirror.ui.FullUiState
import com.aroking.mirror.ui.MainViewModel
import com.aroking.mirror.ui.MirrorProfile
import com.aroking.mirror.ui.Resolution
import com.aroking.mirror.ui.UiState
import com.google.android.material.button.MaterialButtonToggleGroup
import kotlinx.coroutines.launch

class MainActivity : AppCompatActivity() {

    private lateinit var binding: ActivityMainBinding
    private val viewModel: MainViewModel by viewModels()

    private val projectionManager: MediaProjectionManager by lazy {
        getSystemService(MediaProjectionManager::class.java)
    }

    private val projectionLauncher = registerForActivityResult(
        ActivityResultContracts.StartActivityForResult()
    ) { result ->
        if (result.resultCode == Activity.RESULT_OK && result.data != null) {
            // Callback when MediaProjection is successfully bound inside the Foreground Service
            MirrorSession.onProjectionReady = { projection ->
                runOnUiThread {
                    viewModel.startMirroring(projection)
                    Toast.makeText(this, "Screen mirroring active!", Toast.LENGTH_SHORT).show()
                }
            }

            // Android 14/15 HyperOS requirement: Pass result to Foreground Service so getMediaProjection
            // is executed strictly after startForeground(..., FOREGROUND_SERVICE_TYPE_MEDIA_PROJECTION or MICROPHONE)
            val serviceIntent = Intent(this, MirrorService::class.java).apply {
                action = MirrorService.ACTION_START
                putExtra(MirrorService.EXTRA_RESULT_CODE, result.resultCode)
                putExtra(MirrorService.EXTRA_RESULT_DATA, result.data)
            }
            startForegroundService(serviceIntent)
        } else {
            Toast.makeText(this, "Screen capture permission cancelled", Toast.LENGTH_SHORT).show()
        }
    }

    private val permissionLauncher = registerForActivityResult(
        ActivityResultContracts.RequestMultiplePermissions()
    ) {
        val captureIntent = projectionManager.createScreenCaptureIntent()
        projectionLauncher.launch(captureIntent)
    }

    private fun checkPermissionsAndStart() {
        val permissions = mutableListOf<String>()
        if (androidx.core.content.ContextCompat.checkSelfPermission(this, android.Manifest.permission.RECORD_AUDIO) != android.content.pm.PackageManager.PERMISSION_GRANTED) {
            permissions.add(android.Manifest.permission.RECORD_AUDIO)
        }
        if (android.os.Build.VERSION.SDK_INT >= android.os.Build.VERSION_CODES.TIRAMISU) {
            if (androidx.core.content.ContextCompat.checkSelfPermission(this, android.Manifest.permission.POST_NOTIFICATIONS) != android.content.pm.PackageManager.PERMISSION_GRANTED) {
                permissions.add(android.Manifest.permission.POST_NOTIFICATIONS)
            }
        }
        if (permissions.isNotEmpty()) {
            permissionLauncher.launch(permissions.toTypedArray())
        } else {
            val captureIntent = projectionManager.createScreenCaptureIntent()
            projectionLauncher.launch(captureIntent)
        }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)

        // Immersive dark window
        WindowCompat.setDecorFitsSystemWindows(window, false)

        binding = ActivityMainBinding.inflate(layoutInflater)
        setContentView(binding.root)

        // Automatically prepare USB transport on port 7120
        viewModel.connectUsb()

        setupResolutionSpinner()
        setupFpsSpinner()
        setupBitrateSeekbar()
        setupProfileToggle()
        setupButtons()
        observeViewModel()
    }

    private fun setupResolutionSpinner() {
        val options = listOf("720p", "1080p", "Native")
        val adapter = ArrayAdapter(this, android.R.layout.simple_spinner_dropdown_item, options)
        binding.spinnerResolution.adapter = adapter
        binding.spinnerResolution.setSelection(0) // Default 720p

        binding.spinnerResolution.onItemSelectedListener = object : android.widget.AdapterView.OnItemSelectedListener {
            override fun onItemSelected(parent: android.widget.AdapterView<*>?, view: View?, position: Int, id: Long) {
                val res = when (position) {
                    0 -> Resolution.R_720P
                    1 -> Resolution.R_1080P
                    else -> Resolution.R_NATIVE
                }
                viewModel.setResolution(res)
            }
            override fun onNothingSelected(parent: android.widget.AdapterView<*>?) {}
        }
    }

    private fun setupFpsSpinner() {
        val options = listOf("60", "90", "120")
        val adapter = ArrayAdapter(this, android.R.layout.simple_spinner_dropdown_item, options)
        binding.spinnerFps.adapter = adapter
        binding.spinnerFps.setSelection(0) // Default 60

        binding.spinnerFps.onItemSelectedListener = object : android.widget.AdapterView.OnItemSelectedListener {
            override fun onItemSelected(parent: android.widget.AdapterView<*>?, view: View?, position: Int, id: Long) {
                val fps = when (position) {
                    0 -> 60
                    1 -> 90
                    2 -> 120
                    else -> 60
                }
                viewModel.setFps(fps)
            }
            override fun onNothingSelected(parent: android.widget.AdapterView<*>?) {}
        }
    }

    private fun setupBitrateSeekbar() {
        // Range 4–30 Mbps mapped to 0–26 seekbar range
        binding.seekBitrate.min = 4
        binding.seekBitrate.max = 30
        binding.seekBitrate.progress = 8  // Default 8 Mbps for COMPETITIVE
        binding.tvBitrateValue.text = "8 Mbps"

        binding.seekBitrate.setOnSeekBarChangeListener(object : android.widget.SeekBar.OnSeekBarChangeListener {
            override fun onProgressChanged(sb: android.widget.SeekBar, progress: Int, fromUser: Boolean) {
                binding.tvBitrateValue.text = "$progress Mbps"
                if (fromUser) viewModel.setBitrate(progress * 1000)
            }
            override fun onStartTrackingTouch(sb: android.widget.SeekBar) {}
            override fun onStopTrackingTouch(sb: android.widget.SeekBar) {}
        })
    }

    private fun setupProfileToggle() {
        binding.toggleGroupProfile.addOnButtonCheckedListener { _: MaterialButtonToggleGroup, checkedId: Int, isChecked: Boolean ->
            if (!isChecked) return@addOnButtonCheckedListener
            val profile = when (checkedId) {
                binding.btnProfileCompetitive.id  -> MirrorProfile.COMPETITIVE
                binding.btnProfileBalanced.id     -> MirrorProfile.BALANCED
                binding.btnProfileHighQuality.id  -> MirrorProfile.HIGH_QUALITY
                else -> return@addOnButtonCheckedListener
            }
            viewModel.setProfile(profile)
            // Update seekbar to match preset
            val preset = when (profile) {
                MirrorProfile.COMPETITIVE  -> 8
                MirrorProfile.BALANCED     -> 15
                MirrorProfile.HIGH_QUALITY -> 25
            }
            binding.seekBitrate.progress = preset
            binding.tvBitrateValue.text = "$preset Mbps"
        }
        // Select COMPETITIVE by default
        binding.toggleGroupProfile.check(binding.btnProfileCompetitive.id)
    }

    private fun setupButtons() {
        binding.btnConnectUsb.setOnClickListener {
            viewModel.connectUsb()
        }

        binding.btnStartMirroring.setOnClickListener {
            viewModel.connectUsb()
            checkPermissionsAndStart()
        }

        binding.btnStopMirroring.setOnClickListener {
            viewModel.stopMirroring()
            Toast.makeText(this, "Mirroring stopped", Toast.LENGTH_SHORT).show()
        }

        binding.switchGamingProtection.setOnCheckedChangeListener { _, isChecked ->
            viewModel.setGamingProtection(isChecked)
        }

        binding.switchAudio.setOnCheckedChangeListener { _, isChecked ->
            viewModel.setAudioEnabled(isChecked)
        }
    }

    private fun observeViewModel() {
        lifecycleScope.launch {
            repeatOnLifecycle(androidx.lifecycle.Lifecycle.State.STARTED) {
                viewModel.uiState.collect { state -> renderState(state) }
            }
        }
    }

    private fun renderState(state: FullUiState) {
        // Connection status dot + text
        val (statusText, statusColor) = when (state.connectionState) {
            is UiState.Disconnected -> "Not Connected" to getColor(R.color.colorError)
            is UiState.Connecting   -> "Connecting..." to getColor(R.color.colorWarning)
            is UiState.Connected    -> "Connected" to getColor(R.color.colorSuccess)
            is UiState.Mirroring    -> "Mirroring" to getColor(R.color.colorPrimary)
            is UiState.Error        -> "Error: ${(state.connectionState as UiState.Error).message}" to getColor(R.color.colorError)
        }
        binding.tvStatusText.text = statusText
        binding.viewStatusDot.backgroundTintList =
            android.content.res.ColorStateList.valueOf(statusColor)

        // Button states: Start is always available unless already mirroring
        val mirroring = state.connectionState is UiState.Mirroring
        binding.btnStartMirroring.isEnabled = !mirroring
        binding.btnStopMirroring.isEnabled  = mirroring
        binding.btnConnectUsb.isEnabled     = !mirroring

        // Software encoder warning
        binding.bannerSoftwareEncoder.visibility =
            if (state.softwareEncoderWarning) View.VISIBLE else View.GONE

        // Gaming protection switch sync
        binding.switchGamingProtection.isChecked = state.settings.gamingProtection

        // Real-time stats
        val stats = state.stats
        binding.tvStatSourceFps.text   = "%.1f".format(stats.sourceFps)
        binding.tvStatEncodedFps.text  = "%.1f".format(stats.encodedFps)
        binding.tvStatBitrate.text     = "${stats.bitrateKbps} kbps"
        binding.tvStatLatency.text     = "%.0f ms".format(stats.encoderLatencyMs)
        binding.tvStatTemperature.text = "%.1f°C".format(stats.temperatureC)
    }
}

