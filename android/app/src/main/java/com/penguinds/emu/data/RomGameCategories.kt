package com.penguinds.emu.data

import android.content.Context
import org.json.JSONObject
import java.util.Locale

enum class RomGameCategory {
    ADVENTURE,
    PLATFORM,
    RPG,
    RACING,
    PUZZLE,
    ACTION,
    SPORTS,
    SIMULATION,
}

internal object RomGameCategoryCatalog {
    fun load(context: Context): Map<String, RomGameCategory> {
        val json = context.assets.open("game_categories.json").bufferedReader().use { it.readText() }
        val entries = requireNotNull(JSONObject(json).optJSONObject("games")) {
            "game_categories.json must contain a games object"
        }
        return buildMap {
            val keys = entries.keys()
            while (keys.hasNext()) {
                val gameCode = keys.next().uppercase(Locale.ROOT)
                val category = entries.optString(gameCode)
                RomGameCategory.entries.firstOrNull { it.name.equals(category, ignoreCase = true) }
                    ?.let { put(gameCode, it) }
            }
        }
    }
}
