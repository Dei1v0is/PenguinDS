package com.snods.emu.data

import android.content.Context
import android.opengl.EGL14
import android.opengl.EGLConfig
import android.opengl.GLES30
import android.os.Build
import android.util.Log
import com.snods.emu.NativeBridge

object RendererCapabilityProbe {
    private const val TAG = "RendererCapability"
    private const val EGL_OPENGL_ES3_BIT_KHR = 0x0040

    fun logDeviceCapabilities(context: Context) {
        val glesInfo = try {
            probeGles()
        } catch (error: IllegalStateException) {
            "GLES probe failed: ${error.message}"
        }
        val vulkanInfo = NativeBridge.queryVulkanCapabilities()
            ?: "Vulkan loader returned no result"
        val vulkanFeatures = context.packageManager.systemAvailableFeatures
            .filter { it.name?.startsWith("android.hardware.vulkan.") == true }
            .joinToString { "${it.name}=${it.version}" }
            .ifEmpty { "none" }

        Log.i(
            TAG,
            "Android ${Build.VERSION.RELEASE} (API ${Build.VERSION.SDK_INT}); " +
                "$glesInfo; $vulkanInfo; Vulkan features: $vulkanFeatures",
        )
    }

    private fun probeGles(): String {
        val display = EGL14.eglGetDisplay(EGL14.EGL_DEFAULT_DISPLAY)
        check(display != EGL14.EGL_NO_DISPLAY) {
            "eglGetDisplay error 0x${EGL14.eglGetError().toString(16)}"
        }

        val versions = IntArray(2)
        check(EGL14.eglInitialize(display, versions, 0, versions, 1)) {
            "eglInitialize error 0x${EGL14.eglGetError().toString(16)}"
        }

        var context = EGL14.EGL_NO_CONTEXT
        var surface = EGL14.EGL_NO_SURFACE
        try {
            val configAttributes = intArrayOf(
                EGL14.EGL_RENDERABLE_TYPE,
                EGL_OPENGL_ES3_BIT_KHR,
                EGL14.EGL_SURFACE_TYPE,
                EGL14.EGL_PBUFFER_BIT,
                EGL14.EGL_RED_SIZE,
                8,
                EGL14.EGL_GREEN_SIZE,
                8,
                EGL14.EGL_BLUE_SIZE,
                8,
                EGL14.EGL_NONE,
            )
            val configs = arrayOfNulls<EGLConfig>(1)
            val configCount = IntArray(1)
            check(
                EGL14.eglChooseConfig(
                    display,
                    configAttributes,
                    0,
                    configs,
                    0,
                    configs.size,
                    configCount,
                    0,
                ) && configCount[0] > 0,
            ) {
                "eglChooseConfig error 0x${EGL14.eglGetError().toString(16)}"
            }
            val config = checkNotNull(configs[0])
            val contextAttributes = intArrayOf(
                EGL14.EGL_CONTEXT_CLIENT_VERSION,
                3,
                EGL14.EGL_NONE,
            )
            context = EGL14.eglCreateContext(
                display,
                config,
                EGL14.EGL_NO_CONTEXT,
                contextAttributes,
                0,
            )
            check(context != EGL14.EGL_NO_CONTEXT) {
                "eglCreateContext error 0x${EGL14.eglGetError().toString(16)}"
            }
            val surfaceAttributes = intArrayOf(
                EGL14.EGL_WIDTH,
                1,
                EGL14.EGL_HEIGHT,
                1,
                EGL14.EGL_NONE,
            )
            surface = EGL14.eglCreatePbufferSurface(display, config, surfaceAttributes, 0)
            check(surface != EGL14.EGL_NO_SURFACE) {
                "eglCreatePbufferSurface error 0x${EGL14.eglGetError().toString(16)}"
            }
            check(EGL14.eglMakeCurrent(display, surface, surface, context)) {
                "eglMakeCurrent error 0x${EGL14.eglGetError().toString(16)}"
            }

            val version = GLES30.glGetString(GLES30.GL_VERSION) ?: "unknown"
            val vendor = GLES30.glGetString(GLES30.GL_VENDOR) ?: "unknown"
            val renderer = GLES30.glGetString(GLES30.GL_RENDERER) ?: "unknown"
            return "EGL ${versions[0]}.${versions[1]}; GLES=$version; GPU=$vendor / $renderer"
        } finally {
            EGL14.eglMakeCurrent(
                display,
                EGL14.EGL_NO_SURFACE,
                EGL14.EGL_NO_SURFACE,
                EGL14.EGL_NO_CONTEXT,
            )
            if (surface != EGL14.EGL_NO_SURFACE) {
                EGL14.eglDestroySurface(display, surface)
            }
            if (context != EGL14.EGL_NO_CONTEXT) {
                EGL14.eglDestroyContext(display, context)
            }
            EGL14.eglTerminate(display)
        }
    }
}
