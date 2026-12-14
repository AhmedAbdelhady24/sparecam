package com.sparecam.android.protocol

sealed class JsonValue {
    data class Str(val value: String) : JsonValue()
    data class Bool(val value: Boolean) : JsonValue()
    data class IntNum(val value: Long) : JsonValue()
    data class Decimal(val value: Double) : JsonValue()

    fun asString(): String = (this as Str).value
    fun asBool(): Boolean = (this as Bool).value
    fun asInt(): Int = when (this) {
        is IntNum -> value.toInt()
        is Decimal -> value.toInt()
        else -> error("expected number")
    }

    fun asDouble(): Double = when (this) {
        is IntNum -> value.toDouble()
        is Decimal -> value
        else -> error("expected number")
    }
}

object FlatJson {
    fun encode(fields: List<Pair<String, Any?>>): String {
        val builder = StringBuilder("{")
        fields.forEachIndexed { index, (key, value) ->
            if (index > 0) builder.append(',')
            builder.append('"').append(escape(key)).append("\":")
            builder.append(format(value))
        }
        builder.append('}')
        return builder.toString()
    }

    fun parse(json: String): Map<String, JsonValue> {
        val parser = Parser(json)
        val obj = parser.parseObject()
        parser.skipWs()
        if (!parser.done) error("trailing data")
        return obj
    }

    fun formatTenths(value: Double): String {
        val tenths = kotlin.math.round(value * 10.0).toLong()
        val sign = if (tenths < 0) "-" else ""
        val absolute = kotlin.math.abs(tenths)
        return "$sign${absolute / 10}.${absolute % 10}"
    }

    private fun format(value: Any?): String = when (value) {
        null -> "null"
        is Boolean -> if (value) "true" else "false"
        is Int -> value.toString()
        is Long -> value.toString()
        is Double -> formatTenths(value)
        is Float -> formatTenths(value.toDouble())
        is String -> "\"${escape(value)}\""
        else -> error("unsupported json value")
    }

    private fun escape(value: String): String {
        val builder = StringBuilder(value.length)
        value.forEach { ch ->
            when (ch) {
                '\\' -> builder.append("\\\\")
                '"' -> builder.append("\\\"")
                '\n' -> builder.append("\\n")
                '\r' -> builder.append("\\r")
                '\t' -> builder.append("\\t")
                else -> {
                    if (ch.code < 0x20) {
                        builder.append("\\u").append(ch.code.toString(16).padStart(4, '0'))
                    } else {
                        builder.append(ch)
                    }
                }
            }
        }
        return builder.toString()
    }

    private class Parser(private val text: String) {
        private var index = 0
        val done: Boolean get() = index >= text.length

        fun parseObject(): Map<String, JsonValue> {
            skipWs()
            expect('{')
            val map = linkedMapOf<String, JsonValue>()
            skipWs()
            if (peek('}')) {
                index++
                return map
            }
            while (true) {
                skipWs()
                val key = parseString()
                skipWs()
                expect(':')
                skipWs()
                map[key] = parseValue()
                skipWs()
                if (peek('}')) {
                    index++
                    return map
                }
                expect(',')
            }
        }

        fun skipWs() {
            while (index < text.length && text[index].isWhitespace()) index++
        }

        private fun parseValue(): JsonValue {
            if (index >= text.length) error("unexpected end")
            return when (val ch = text[index]) {
                '"' -> JsonValue.Str(parseString())
                't', 'f' -> JsonValue.Bool(parseLiteral())
                '-', in '0'..'9' -> parseNumber()
                else -> error("bad value $ch")
            }
        }

        private fun parseString(): String {
            expect('"')
            val builder = StringBuilder()
            while (index < text.length) {
                val ch = text[index++]
                if (ch == '"') return builder.toString()
                if (ch != '\\') {
                    builder.append(ch)
                    continue
                }
                if (index >= text.length) error("bad escape")
                when (val esc = text[index++]) {
                    '"' -> builder.append('"')
                    '\\' -> builder.append('\\')
                    '/' -> builder.append('/')
                    'n' -> builder.append('\n')
                    'r' -> builder.append('\r')
                    't' -> builder.append('\t')
                    'u' -> {
                        if (index + 4 > text.length) error("bad unicode escape")
                        val hex = text.substring(index, index + 4)
                        index += 4
                        builder.append(hex.toInt(16).toChar())
                    }
                    else -> error("bad escape")
                }
            }
            error("unterminated string")
        }

        private fun parseLiteral(): Boolean {
            if (text.startsWith("true", index)) {
                index += 4
                return true
            }
            if (text.startsWith("false", index)) {
                index += 5
                return false
            }
            error("bad literal")
        }

        private fun parseNumber(): JsonValue {
            val start = index
            if (peek('-')) index++
            while (index < text.length && text[index].isDigit()) index++
            var decimal = false
            if (peek('.')) {
                decimal = true
                index++
                while (index < text.length && text[index].isDigit()) index++
            }
            val token = text.substring(start, index)
            return if (decimal) JsonValue.Decimal(token.toDouble()) else JsonValue.IntNum(token.toLong())
        }

        private fun peek(ch: Char) = index < text.length && text[index] == ch

        private fun expect(ch: Char) {
            if (!peek(ch)) error("expected $ch")
            index++
        }
    }
}
