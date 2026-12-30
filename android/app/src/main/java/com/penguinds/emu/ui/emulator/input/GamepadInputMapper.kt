package com.penguinds.emu.ui.emulator.input

import android.content.Context
import android.hardware.input.InputManager
import android.os.Build
import android.view.InputDevice
import android.view.KeyEvent
import android.view.MotionEvent
import com.penguinds.emu.Buttons

/**
 * Utilidad compartida para mandos físicos (USB y Bluetooth):
 * detección de dispositivos, lectura de ejes analógicos / HAT / gatillos L2-R2
 * y conversión de códigos sintéticos para mapeo persistente.
 */
object GamepadInputMapper {

    // Códigos negativos sintéticos para mapear ejes de mandos USB/BT sin chocar con KEYCODE_*.
    const val AXIS_HAT_LEFT = -1001
    const val AXIS_HAT_RIGHT = -1002
    const val AXIS_HAT_UP = -1003
    const val AXIS_HAT_DOWN = -1004
    const val AXIS_LEFT_STICK_LEFT = -1011
    const val AXIS_LEFT_STICK_RIGHT = -1012
    const val AXIS_LEFT_STICK_UP = -1013
    const val AXIS_LEFT_STICK_DOWN = -1014
    const val AXIS_LTRIGGER_PRESS = -1021
    const val AXIS_RTRIGGER_PRESS = -1022

    private val ALL_AXIS_CODES = setOf(
        AXIS_HAT_LEFT,
        AXIS_HAT_RIGHT,
        AXIS_HAT_UP,
        AXIS_HAT_DOWN,
        AXIS_LEFT_STICK_LEFT,
        AXIS_LEFT_STICK_RIGHT,
        AXIS_LEFT_STICK_UP,
        AXIS_LEFT_STICK_DOWN,
        AXIS_LTRIGGER_PRESS,
        AXIS_RTRIGGER_PRESS,
    )

    const val STICK_DEADZONE = 0.38f
    const val HAT_DEADZONE = 0.50f
    const val TRIGGER_THRESHOLD = 0.45f

    fun isAxisCode(code: Int): Boolean = code in ALL_AXIS_CODES

    fun isValidPersistedCode(code: Int): Boolean =
        code == KeyEvent.KEYCODE_UNKNOWN || code > 0 || isAxisCode(code)

    fun isExternalGamepad(device: InputDevice?): Boolean {
        if (device == null || device.isVirtual) return false
        val sources = device.sources
        if ((sources and InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD) {
            return true
        }
        val isJoystick = (sources and InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK
        if (isJoystick && (device.controllerNumber > 0 || device.isExternal)) {
            val hasStickOrHat = device.motionRanges.any { range ->
                range.axis == MotionEvent.AXIS_X ||
                    range.axis == MotionEvent.AXIS_Y ||
                    range.axis == MotionEvent.AXIS_HAT_X ||
                    range.axis == MotionEvent.AXIS_HAT_Y
            }
            if (hasStickOrHat) return true
        }
        return false
    }

    fun connectedGamepads(context: Context): List<InputDevice> {
        val result = ArrayList<InputDevice>()
        val inputManager = context.getSystemService(Context.INPUT_SERVICE) as? InputManager
        val ids = inputManager?.inputDeviceIds ?: InputDevice.getDeviceIds()
        for (id in ids) {
            val dev = inputManager?.getInputDevice(id) ?: InputDevice.getDevice(id) ?: continue
            if (isExternalGamepad(dev)) {
                result.add(dev)
            }
        }
        return result.distinctBy { "${it.vendorId}:${it.productId}:${it.name}" }
    }

    fun isUsbDevice(device: InputDevice): Boolean {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
            val desc = device.descriptor.lowercase()
            if (desc.contains("usb")) return true
        }
        val name = device.name.lowercase()
        if (name.contains("usb") || name.contains("wired")) return true
        if (name.contains("bluetooth") || name.contains("wireless") || name.contains("bt ")) return false
        return !device.isExternal
    }

    fun isGamepadOrJoystickMotion(event: MotionEvent): Boolean {
        if (event.actionMasked != MotionEvent.ACTION_MOVE) return false
        val src = event.source
        return (src and InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK ||
            (src and InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD ||
            (src and InputDevice.SOURCE_DPAD) == InputDevice.SOURCE_DPAD
    }

    fun shouldIgnoreSystemKey(keyCode: Int): Boolean = when (keyCode) {
        KeyEvent.KEYCODE_BACK,
        KeyEvent.KEYCODE_HOME,
        KeyEvent.KEYCODE_APP_SWITCH,
        KeyEvent.KEYCODE_POWER,
        KeyEvent.KEYCODE_VOLUME_UP,
        KeyEvent.KEYCODE_VOLUME_DOWN,
        KeyEvent.KEYCODE_VOLUME_MUTE,
        KeyEvent.KEYCODE_CAMERA,
        KeyEvent.KEYCODE_HEADSETHOOK,
        KeyEvent.KEYCODE_MEDIA_PLAY_PAUSE,
        -> true
        else -> false
    }

    fun extractActiveAxisCodes(event: MotionEvent): Set<Int> {
        val active = LinkedHashSet<Int>(4)
        val hatX = centeredAxis(event, MotionEvent.AXIS_HAT_X)
        val hatY = centeredAxis(event, MotionEvent.AXIS_HAT_Y)
        if (hatX <= -HAT_DEADZONE) active.add(AXIS_HAT_LEFT)
        if (hatX >= HAT_DEADZONE) active.add(AXIS_HAT_RIGHT)
        if (hatY <= -HAT_DEADZONE) active.add(AXIS_HAT_UP)
        if (hatY >= HAT_DEADZONE) active.add(AXIS_HAT_DOWN)

        val stickX = centeredAxis(event, MotionEvent.AXIS_X)
        val stickY = centeredAxis(event, MotionEvent.AXIS_Y)
        if (stickX <= -STICK_DEADZONE) active.add(AXIS_LEFT_STICK_LEFT)
        if (stickX >= STICK_DEADZONE) active.add(AXIS_LEFT_STICK_RIGHT)
        if (stickY <= -STICK_DEADZONE) active.add(AXIS_LEFT_STICK_UP)
        if (stickY >= STICK_DEADZONE) active.add(AXIS_LEFT_STICK_DOWN)

        val lt = maxOf(
            event.getAxisValue(MotionEvent.AXIS_LTRIGGER),
            event.getAxisValue(MotionEvent.AXIS_BRAKE),
        )
        val rt = maxOf(
            event.getAxisValue(MotionEvent.AXIS_RTRIGGER),
            event.getAxisValue(MotionEvent.AXIS_GAS),
        )
        if (lt >= TRIGGER_THRESHOLD) active.add(AXIS_LTRIGGER_PRESS)
        if (rt >= TRIGGER_THRESHOLD) active.add(AXIS_RTRIGGER_PRESS)
        return active
    }

    /**
     * Traduce ejes activos a la máscara DS: respeta cualquier mapeo explícito del usuario
     * y usa equivalencias naturales (HAT/Stick Izq. -> Cruceta, L2/R2 -> L/R) cuando el eje
     * no está reasignado a otro botón.
     */
    fun computeMotionButtonMask(event: MotionEvent, mappings: Map<Int, Int>): Int {
        val activeAxes = extractActiveAxisCodes(event)
        if (activeAxes.isEmpty()) return 0

        val explicitAxisTargets = HashMap<Int, Int>(4)
        for ((dsButton, mappedCode) in mappings) {
            if (isAxisCode(mappedCode)) {
                explicitAxisTargets[mappedCode] = (explicitAxisTargets[mappedCode] ?: 0) or dsButton
            }
        }

        var mask = 0
        for (axisCode in activeAxes) {
            val mappedMask = explicitAxisTargets[axisCode]
            if (mappedMask != null) {
                mask = mask or mappedMask
                continue
            }
            mask = mask or when (axisCode) {
                AXIS_HAT_LEFT, AXIS_LEFT_STICK_LEFT -> Buttons.LEFT
                AXIS_HAT_RIGHT, AXIS_LEFT_STICK_RIGHT -> Buttons.RIGHT
                AXIS_HAT_UP, AXIS_LEFT_STICK_UP -> Buttons.UP
                AXIS_HAT_DOWN, AXIS_LEFT_STICK_DOWN -> Buttons.DOWN
                AXIS_LTRIGGER_PRESS -> Buttons.L
                AXIS_RTRIGGER_PRESS -> Buttons.R
                else -> 0
            }
        }
        return mask
    }

    /**
     * Devuelve el primer eje activo detectado para el diálogo de mapeo.
     */
    fun detectCapturedAxisCode(event: MotionEvent): Int? {
        if (!isGamepadOrJoystickMotion(event)) return null
        return extractActiveAxisCodes(event).firstOrNull()
    }

    private fun centeredAxis(event: MotionEvent, axis: Int): Float {
        val value = event.getAxisValue(axis)
        val range = event.device?.getMotionRange(axis, event.source)
        val flat = range?.flat ?: 0f
        return if (kotlin.math.abs(value) <= flat) 0f else value
    }

    fun formatKeyCode(keyCode: Int, unassignedLabel: String): String = when (keyCode) {
        KeyEvent.KEYCODE_UNKNOWN -> unassignedLabel
        AXIS_HAT_UP -> "HAT ↑"
        AXIS_HAT_DOWN -> "HAT ↓"
        AXIS_HAT_LEFT -> "HAT ←"
        AXIS_HAT_RIGHT -> "HAT →"
        AXIS_LEFT_STICK_UP -> "Stick ↑"
        AXIS_LEFT_STICK_DOWN -> "Stick ↓"
        AXIS_LEFT_STICK_LEFT -> "Stick ←"
        AXIS_LEFT_STICK_RIGHT -> "Stick →"
        AXIS_LTRIGGER_PRESS -> "LT (L2)"
        AXIS_RTRIGGER_PRESS -> "RT (R2)"
        KeyEvent.KEYCODE_DPAD_UP -> "↑"
        KeyEvent.KEYCODE_DPAD_DOWN -> "↓"
        KeyEvent.KEYCODE_DPAD_LEFT -> "←"
        KeyEvent.KEYCODE_DPAD_RIGHT -> "→"
        KeyEvent.KEYCODE_BUTTON_A -> "A"
        KeyEvent.KEYCODE_BUTTON_B -> "B"
        KeyEvent.KEYCODE_BUTTON_X -> "X"
        KeyEvent.KEYCODE_BUTTON_Y -> "Y"
        KeyEvent.KEYCODE_BUTTON_L1 -> "L1 (LB)"
        KeyEvent.KEYCODE_BUTTON_R1 -> "R1 (RB)"
        KeyEvent.KEYCODE_BUTTON_L2 -> "L2 (LT)"
        KeyEvent.KEYCODE_BUTTON_R2 -> "R2 (RT)"
        KeyEvent.KEYCODE_BUTTON_THUMBL -> "L3"
        KeyEvent.KEYCODE_BUTTON_THUMBR -> "R3"
        KeyEvent.KEYCODE_BUTTON_START -> "START"
        KeyEvent.KEYCODE_BUTTON_SELECT -> "SELECT"
        KeyEvent.KEYCODE_BUTTON_MODE -> "MODE"
        else -> KeyEvent.keyCodeToString(keyCode)
            .removePrefix("KEYCODE_")
            .removePrefix("BUTTON_")
            .replace('_', ' ')
    }
}
