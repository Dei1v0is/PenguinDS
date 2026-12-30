package com.penguinds.emu.data

import java.util.Locale

data class DsMultiplayerSupport(
    val multiCardMaxPlayers: Int,
    val downloadPlayMaxPlayers: Int,
    val isKnown: Boolean,
) {
    fun effectiveHostMultiCardPlayers(): Int =
        if (isKnown) multiCardMaxPlayers.coerceIn(1, MAX_HOST_PLAYERS) else MAX_HOST_PLAYERS

    fun effectiveHostDownloadPlayPlayers(): Int =
        if (isKnown) downloadPlayMaxPlayers.coerceIn(0, MAX_HOST_PLAYERS) else MAX_HOST_PLAYERS

    val supportsMultiCard: Boolean
        get() = !isKnown || multiCardMaxPlayers >= 2

    val supportsDownloadPlay: Boolean
        get() = !isKnown || downloadPlayMaxPlayers >= 2

    val isSinglePlayerOnly: Boolean
        get() = isKnown && multiCardMaxPlayers <= 1 && downloadPlayMaxPlayers <= 0

    fun maxPlayersForMode(downloadPlay: Boolean): Int =
        if (downloadPlay) effectiveHostDownloadPlayPlayers() else effectiveHostMultiCardPlayers()

    fun supportsMode(downloadPlay: Boolean): Boolean =
        if (downloadPlay) supportsDownloadPlay else supportsMultiCard

    companion object {
        const val MAX_HOST_PLAYERS = 8
        const val MAX_HOST_GUESTS = MAX_HOST_PLAYERS - 1
    }
}

/**
 * Verified local wireless multiplayer and DS Download Play player limits keyed by
 * 3-character Nintendo DS game-code prefix (covers regional variants USA/EUR/JPN/etc.).
 *
 * Unknown games are explicitly returned with [DsMultiplayerSupport.isKnown] = false so the UI
 * never fabricates player counts.
 */
object DsMultiplayerCatalog {
    const val MAX_HOST_PLAYERS = DsMultiplayerSupport.MAX_HOST_PLAYERS

    private val entries: Map<String, Pair<Int, Int>> = mapOf(
        // Multi-Card to DS Download Play (max players each; 0 = no DLP gameplay)
        "AMC" to (8 to 8),   // Mario Kart DS
        "A2D" to (4 to 4),   // New Super Mario Bros. (Minigames: 4p Multi-Card & DLP; Mario vs. Luigi: 2p)
        "A8T" to (4 to 4),   // Mario Party DS
        "ATD" to (8 to 8),   // Clubhouse Games / 42 All-Time Classics
        "ACD" to (8 to 8),   // Clubhouse Games (alt regional prefix)
        "A2K" to (8 to 8),   // Clubhouse Games (alt regional prefix)
        "ATR" to (10 to 10), // Tetris DS (up to 10p Multi-Card & DLP; Host caps at 8)
        "ABM" to (8 to 8),   // Bomberman DS
        "ABX" to (8 to 8),   // Bomberman Land Touch!
        "YB2" to (8 to 8),   // Bomberman Land Touch! 2 (Battle Mode 8p local; Attractions/Wi-Fi 4p)
        "ASM" to (4 to 4),   // Super Mario 64 DS
        "AMH" to (4 to 4),   // Metroid Prime Hunters
        "ADK" to (8 to 8),   // Diddy Kong Racing DS (up to 8p Multi-Card & DLP)
        "AWD" to (8 to 8),   // Diddy Kong Racing DS (alt prefix)
        "YKW" to (4 to 4),   // Kirby Super Star Ultra (4p Group Sub-Games Multi-Card & DLP; 2p co-op)
        "AKQ" to (4 to 4),   // Kirby: Squeak Squad / Mouse Attack (4p Sub-Games Multi-Card & DLP)
        "ASF" to (6 to 6),   // Star Fox Command
        "ADM" to (4 to 0),   // Animal Crossing: Wild World
        "AWR" to (8 to 8),   // Advance Wars: Dual Strike (8p local / DLP Combat demo)
        "AY9" to (4 to 4),   // Mario & Sonic at the Olympic Games
        "COL" to (4 to 4),   // Mario & Sonic at the Olympic Winter Games
        "AND" to (16 to 16), // Brain Age
        "ANP" to (16 to 16), // Brain Age 2
        "ASC" to (2 to 2),   // Sonic Rush
        "A3Y" to (2 to 2),   // Sonic Rush Adventure
        "BXS" to (2 to 2),   // Sonic Colors
        "CS3" to (4 to 2),   // Sonic & Sega All-Stars Racing (4p Multi-Card, 2p DLP)
        "YKG" to (4 to 0),   // Kingdom Hearts 358/2 Days (4p Mission Mode Multi-Card, no DLP)
        "AYI" to (2 to 2),   // Yoshi Touch & Go
        "AB3" to (4 to 4),   // Mario Hoops 3-on-3 / Mario Slam Basketball
        "ACV" to (2 to 0),   // Castlevania: Dawn of Sorrow
        "ACB" to (2 to 0),   // Castlevania: Portrait of Ruin
        "YR9" to (2 to 0),   // Castlevania: Order of Ecclesia
        "YDQ" to (4 to 0),   // Dragon Quest IX
        "AZE" to (2 to 2),   // The Legend of Zelda: Phantom Hourglass
        "BKI" to (4 to 4),   // The Legend of Zelda: Spirit Tracks
        "AZW" to (1 to 0),   // WarioWare: Touched!
        "ANW" to (2 to 0),   // Need for Speed: Most Wanted (2p Multi-Card, no DLP)
        // Pokémon Gen 4 / Gen 5 (Multi-Card local wireless only, no DLP gameplay)
        "ADA" to (4 to 0),   // Pokémon Diamond
        "APA" to (4 to 0),   // Pokémon Pearl
        "CPU" to (4 to 0),   // Pokémon Platinum
        "IPK" to (4 to 0),   // Pokémon HeartGold
        "IPG" to (4 to 0),   // Pokémon SoulSilver
        "IRB" to (4 to 0),   // Pokémon Black
        "IRA" to (4 to 0),   // Pokémon White
        "IRE" to (4 to 0),   // Pokémon Black 2
        "IRD" to (4 to 0),   // Pokémon White 2
    )

    fun lookup(gameCode: String?): DsMultiplayerSupport {
        val cleaned = gameCode?.trim()?.uppercase(Locale.ROOT).orEmpty()
        if (cleaned.length < 3) {
            return DsMultiplayerSupport(
                multiCardMaxPlayers = MAX_HOST_PLAYERS,
                downloadPlayMaxPlayers = MAX_HOST_PLAYERS,
                isKnown = false,
            )
        }
        val prefix = cleaned.substring(0, 3)
        val match = entries[prefix]
        return if (match != null) {
            DsMultiplayerSupport(
                multiCardMaxPlayers = match.first,
                downloadPlayMaxPlayers = match.second,
                isKnown = true,
            )
        } else {
            DsMultiplayerSupport(
                multiCardMaxPlayers = MAX_HOST_PLAYERS,
                downloadPlayMaxPlayers = MAX_HOST_PLAYERS,
                isKnown = false,
            )
        }
    }

    fun clampGuestsForHost(maxPlayers: Int): Int =
        (maxPlayers.coerceIn(2, MAX_HOST_PLAYERS)) - 1
}
