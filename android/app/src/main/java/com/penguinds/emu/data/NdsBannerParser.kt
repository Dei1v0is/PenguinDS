package com.penguinds.emu.data

import android.content.ContentResolver
import android.graphics.Bitmap
import android.graphics.Color
import android.net.Uri
import java.io.FileInputStream
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.nio.channels.FileChannel
import java.nio.charset.StandardCharsets
import java.util.Locale

data class ParsedRomBanner(
    val title: String,
    val subtitle: String,
    val gameCode: String,
    val iconBitmap: Bitmap?,
    val developer: String = "",
    val languages: List<String> = emptyList(),
)

/**
 * Lector rápido del encabezado y banner de una ROM de Nintendo DS (.nds).
 * Lee únicamente los bytes de cabecera (0x80) y del bloque de banner (0x840) usando FileChannel.
 */
object NdsBannerParser {

    private const val HEADER_READ_SIZE = 0x80
    private const val BANNER_OFFSET_POS = 0x68
    private const val BANNER_MIN_SIZE = 0x840
    private const val ICON_DATA_OFFSET = 0x20
    private const val ICON_PALETTE_OFFSET = 0x220
    private const val ICON_SIZE = 32

    private const val TITLE_OFFSET_JA = 0x240
    private const val TITLE_OFFSET_EN = 0x340
    private const val TITLE_OFFSET_ES = 0x740
    private const val TITLE_BYTE_LEN = 256

    private val PRESERVED_UPPERCASE_WORDS = setOf(
        "DS", "2D", "3D", "HD", "DX", "EX", "VS", "TV",
        "II", "III", "IV", "VI", "VII", "VIII", "IX", "XI", "XII",
        "RPG", "FPS", "USA", "EUR", "JPN", "PAL",
        "WWE", "NBA", "NFL", "FIFA", "NHL", "MLB", "GTA", "LEGO", "SNK", "UFC",
        "GT", "DJ", "OK", "VR", "AR", "XP", "SP", "GX",
        "UK", "EU", "JP", "KO", "ZH", "ES", "FR", "DE", "IT",
        "NES", "SNES", "N64", "GBA", "GBC", "GCN", "PSP", "PS1", "PS2",
    )

    private val MINOR_WORDS = setOf(
        "of", "the", "and", "in", "on", "at", "to", "for", "an", "by", "a",
        "de", "del", "la", "el", "los", "las", "en", "con", "sin", "por", "para", "y", "e", "o",
    )

    private val TOKEN_REGEX = Regex("[\\p{L}\\p{N}]+(?:'[\\p{L}]+)?")

    fun cleanFileName(fileName: String): String {
        val stem = fileName.substringBeforeLast('.', fileName)
        val cleaned = stem.replace(Regex("\\s*\\([^)]*\\)"), " ").trim()
        return cleaned.ifBlank { stem }
    }

    /**
     * Convierte títulos en MAYÚSCULAS (p. ej. "MARIO PARTY DS") a formato título legible
     * ("Mario Party DS") sin alterar títulos que ya mezclan mayúsculas y minúsculas.
     */
    fun formatDisplayTitle(raw: String): String {
        val normalized = raw.trim().replace(Regex("\\s+"), " ")
        if (normalized.isEmpty()) return normalized
        val letters = normalized.filter { it.isLetter() }
        if (letters.length < 4 || letters.any { it.isLowerCase() }) return normalized

        val locale = Locale.ROOT
        val result = StringBuilder(normalized.length)
        var lastEnd = 0
        var wordIndex = 0

        for (match in TOKEN_REGEX.findAll(normalized)) {
            val separator = normalized.substring(lastEnd, match.range.first)
            result.append(separator)
            val afterClauseBreak = wordIndex == 0 ||
                separator.any { it == ':' || it == '-' || it == '–' || it == '—' || it == '/' || it == '(' || it == '[' }
            val token = match.value
            val upper = token.uppercase(locale)
            val lower = token.lowercase(locale)

            val formatted = when {
                upper == "DSI" -> "DSi"
                upper in PRESERVED_UPPERCASE_WORDS -> upper
                !afterClauseBreak && lower in MINOR_WORDS -> lower
                token.length == 1 && (upper == "I" || upper == "V" || upper == "X" || upper == "Z") -> upper
                '\'' in lower -> {
                    val parts = lower.split('\'', limit = 2)
                    val head = parts[0].replaceFirstChar { it.titlecase(locale) }
                    val tail = parts[1]
                    val keepTailLower = tail in setOf("s", "t", "m", "d", "re", "ve", "ll")
                    val formattedTail = if (keepTailLower) tail else tail.replaceFirstChar { it.titlecase(locale) }
                    "$head'$formattedTail"
                }
                else -> lower.replaceFirstChar { it.titlecase(locale) }
            }
            result.append(formatted)
            lastEnd = match.range.last + 1
            wordIndex++
        }
        if (lastEnd < normalized.length) {
            result.append(normalized.substring(lastEnd))
        }
        return result.toString()
    }

    private val MAKER_CODES = mapOf(
        "01" to "Nintendo",
        "08" to "Capcom",
        "41" to "Ubisoft",
        "4Q" to "Disney Interactive",
        "52" to "Activision",
        "54" to "Rockstar Games",
        "5G" to "Level-5",
        "64" to "LucasArts",
        "69" to "Electronic Arts",
        "70" to "Atari",
        "78" to "THQ",
        "8P" to "SEGA",
        "99" to "Rising Star Games",
        "A4" to "Konami",
        "AF" to "Bandai Namco",
        "B2" to "Bandai Namco",
        "EB" to "Atlus",
        "GD" to "Square Enix",
        "WR" to "Warner Bros.",
    )

    fun resolvePublisher(makerCode: String, bannerDeveloper: String): String {
        val code = makerCode.trim().uppercase(Locale.ROOT)
        MAKER_CODES[code]?.let { return it }
        val dev = bannerDeveloper.trim()
        // Evita mostrar continuaciones del título como si fueran el nombre del estudio.
        if (dev.isNotBlank() && dev.length <= 28 && !dev.contains(':') && !dev.contains('!')) {
            return formatDisplayTitle(dev)
        }
        return ""
    }

    fun parseHeaderBytes(header: ByteArray, fileName: String): ParsedRomBanner {
        val fallbackTitle = cleanFileName(fileName)
        if (header.size < 0x10) {
            return ParsedRomBanner(fallbackTitle, "", "", null)
        }
        val gameCode = decodeAscii(header, 0x0C, 4)
        val makerCode = if (header.size >= 0x12) decodeAscii(header, 0x10, 2) else ""
        val headerTitle = decodeAscii(header, 0x00, 12)
        return ParsedRomBanner(
            title = formatDisplayTitle(headerTitle.ifBlank { fallbackTitle }),
            subtitle = "",
            gameCode = gameCode,
            iconBitmap = null,
            developer = resolvePublisher(makerCode, ""),
        )
    }

    fun parse(contentResolver: ContentResolver, uri: Uri, fileName: String): ParsedRomBanner {
        val fallbackTitle = cleanFileName(fileName)
        return runCatching {
            contentResolver.openFileDescriptor(uri, "r")?.use { pfd ->
                FileInputStream(pfd.fileDescriptor).use { fis ->
                    val channel = fis.channel
                    val header = readBytesAt(channel, 0L, HEADER_READ_SIZE)
                    if (header == null || header.size < BANNER_OFFSET_POS + 4) {
                        return ParsedRomBanner(fallbackTitle, "", "", null)
                    }

                    val gameCode = decodeAscii(header, 0x0C, 4)
                    val makerCode = decodeAscii(header, 0x10, 2)
                    val headerTitle = decodeAscii(header, 0x00, 12)
                    val bannerOffset = ByteBuffer.wrap(header, BANNER_OFFSET_POS, 4)
                        .order(ByteOrder.LITTLE_ENDIAN)
                        .int
                        .toLong() and 0xFFFFFFFFL

                    if (bannerOffset < 0x200L || bannerOffset + BANNER_MIN_SIZE > channel.size()) {
                        return ParsedRomBanner(
                            title = formatDisplayTitle(headerTitle.ifBlank { fallbackTitle }),
                            subtitle = "",
                            gameCode = gameCode,
                            iconBitmap = null,
                            developer = resolvePublisher(makerCode, ""),
                        )
                    }

                    val banner = readBytesAt(channel, bannerOffset, BANNER_MIN_SIZE)
                        ?: return ParsedRomBanner(
                            formatDisplayTitle(fallbackTitle),
                            "",
                            gameCode,
                            null,
                            developer = resolvePublisher(makerCode, ""),
                        )

                    val version = ByteBuffer.wrap(banner, 0, 2)
                        .order(ByteOrder.LITTLE_ENDIAN)
                        .short
                        .toInt() and 0xFFFF
                    if (version == 0) {
                        return ParsedRomBanner(
                            title = formatDisplayTitle(headerTitle.ifBlank { fallbackTitle }),
                            subtitle = "",
                            gameCode = gameCode,
                            iconBitmap = null,
                            developer = resolvePublisher(makerCode, ""),
                        )
                    }

                    val rawTitle = selectLocalizedTitle(banner)
                    val (title, subtitle, developer) = splitBannerTitle(
                        rawTitle = rawTitle,
                        fallback = headerTitle.ifBlank { fallbackTitle },
                    )
                    val icon = decodeIconBitmap(banner)
                    ParsedRomBanner(
                        title = formatDisplayTitle(title),
                        subtitle = formatDisplayTitle(subtitle),
                        gameCode = gameCode,
                        iconBitmap = icon,
                        developer = resolvePublisher(makerCode, developer),
                        languages = languagesForVersion(version),
                    )
                }
            }
        }.getOrNull() ?: ParsedRomBanner(fallbackTitle, "", "", null)
    }

    private fun readBytesAt(channel: FileChannel, offset: Long, length: Int): ByteArray? {
        if (offset < 0 || offset >= channel.size()) return null
        val available = (channel.size() - offset).coerceAtMost(length.toLong()).toInt()
        if (available <= 0) return null
        val buf = ByteBuffer.allocate(available)
        channel.position(offset)
        while (buf.hasRemaining()) {
            val read = channel.read(buf)
            if (read <= 0) break
        }
        return if (buf.position() == available) buf.array() else null
    }

    private fun decodeAscii(bytes: ByteArray, offset: Int, maxLen: Int): String {
        if (offset + maxLen > bytes.size) return ""
        var len = 0
        while (len < maxLen && bytes[offset + len].toInt() != 0) {
            len++
        }
        return String(bytes, offset, len, StandardCharsets.US_ASCII).trim()
    }

    private fun selectLocalizedTitle(banner: ByteArray): String {
        val isSpanish = Locale.getDefault().language.equals("es", ignoreCase = true)
        val order = if (isSpanish) {
            intArrayOf(TITLE_OFFSET_ES, TITLE_OFFSET_EN, TITLE_OFFSET_JA)
        } else {
            intArrayOf(TITLE_OFFSET_EN, TITLE_OFFSET_ES, TITLE_OFFSET_JA)
        }
        for (off in order) {
            val text = decodeUtf16Le(banner, off, TITLE_BYTE_LEN)
            if (text.isNotBlank()) return text
        }
        return ""
    }

    private fun decodeUtf16Le(bytes: ByteArray, offset: Int, byteLen: Int): String {
        if (offset + byteLen > bytes.size) return ""
        var endByte = offset
        while (endByte + 1 < offset + byteLen) {
            if (bytes[endByte].toInt() == 0 && bytes[endByte + 1].toInt() == 0) break
            endByte += 2
        }
        if (endByte <= offset) return ""
        return String(bytes, offset, endByte - offset, StandardCharsets.UTF_16LE).trim()
    }

    private fun splitBannerTitle(rawTitle: String, fallback: String): Triple<String, String, String> {
        if (rawTitle.isBlank()) return Triple(fallback, "", "")
        val lines = rawTitle
            .replace("\r\n", "\n")
            .split('\n')
            .map { it.trim() }
            .filter { it.isNotEmpty() }
        return Triple(
            first = lines.getOrNull(0) ?: fallback,
            second = lines.getOrNull(1).orEmpty(),
            third = lines.getOrNull(2).orEmpty(),
        )
    }

    private fun languagesForVersion(version: Int): List<String> = when (version) {
        1 -> listOf("JP", "EN", "FR", "DE", "IT", "ES")
        2 -> listOf("JP", "EN", "FR", "DE", "IT", "ES", "ZH")
        3, 0x0103 -> listOf("JP", "EN", "FR", "DE", "IT", "ES", "ZH", "KO")
        else -> emptyList()
    }

    private fun decodeIconBitmap(banner: ByteArray): Bitmap? {
        if (banner.size < ICON_PALETTE_OFFSET + 32) return null

        val palette = IntArray(16)
        palette[0] = Color.TRANSPARENT
        for (i in 1 until 16) {
            val pos = ICON_PALETTE_OFFSET + i * 2
            val lo = banner[pos].toInt() and 0xFF
            val hi = banner[pos + 1].toInt() and 0xFF
            val rgb555 = lo or (hi shl 8)
            val r5 = rgb555 and 0x1F
            val g5 = (rgb555 ushr 5) and 0x1F
            val b5 = (rgb555 ushr 10) and 0x1F
            val r = (r5 shl 3) or (r5 ushr 2)
            val g = (g5 shl 3) or (g5 ushr 2)
            val b = (b5 shl 3) or (b5 ushr 2)
            palette[i] = Color.argb(255, r, g, b)
        }

        val pixels = IntArray(ICON_SIZE * ICON_SIZE)
        for (tileY in 0 until 4) {
            for (tileX in 0 until 4) {
                val tileBase = ICON_DATA_OFFSET + (tileY * 4 + tileX) * 32
                for (py in 0 until 8) {
                    val rowBase = tileBase + py * 4
                    val dstY = tileY * 8 + py
                    for (pxPair in 0 until 4) {
                        val b = banner[rowBase + pxPair].toInt() and 0xFF
                        val leftIdx = b and 0x0F
                        val rightIdx = (b ushr 4) and 0x0F
                        val dstX = tileX * 8 + pxPair * 2
                        pixels[dstY * ICON_SIZE + dstX] = palette[leftIdx]
                        pixels[dstY * ICON_SIZE + dstX + 1] = palette[rightIdx]
                    }
                }
            }
        }

        val bitmap = Bitmap.createBitmap(pixels, ICON_SIZE, ICON_SIZE, Bitmap.Config.ARGB_8888)
        return Bitmap.createScaledBitmap(bitmap, ICON_SIZE * 4, ICON_SIZE * 4, false).also {
            if (it !== bitmap) bitmap.recycle()
        }
    }
}
