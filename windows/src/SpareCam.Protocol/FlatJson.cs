using System.Globalization;
using System.Text;

namespace SpareCam;

public abstract record JsonValue
{
    public sealed record JsonString(string Value) : JsonValue;
    public sealed record JsonBool(bool Value) : JsonValue;
    public sealed record JsonInt(long Value) : JsonValue;
    public sealed record JsonDecimal(double Value) : JsonValue;

    public string AsString() => this switch
    {
        JsonString s => s.Value,
        _ => throw new FormatException("expected string"),
    };

    public bool AsBool() => this switch
    {
        JsonBool b => b.Value,
        _ => throw new FormatException("expected bool"),
    };

    public int AsInt() => this switch
    {
        JsonInt i => checked((int)i.Value),
        JsonDecimal d => checked((int)d.Value),
        _ => throw new FormatException("expected number"),
    };

    public double AsDouble() => this switch
    {
        JsonInt i => i.Value,
        JsonDecimal d => d.Value,
        _ => throw new FormatException("expected number"),
    };
}

public static class FlatJson
{
    public static string Encode(IReadOnlyList<(string Key, object? Value)> fields)
    {
        var builder = new StringBuilder();
        builder.Append('{');
        for (var i = 0; i < fields.Count; i++)
        {
            if (i > 0)
            {
                builder.Append(',');
            }
            builder.Append('"');
            builder.Append(Escape(fields[i].Key));
            builder.Append("\":");
            builder.Append(Format(fields[i].Value));
        }
        builder.Append('}');
        return builder.ToString();
    }

    public static Dictionary<string, JsonValue> Parse(string json)
    {
        var parser = new Parser(json);
        var obj = parser.ParseObject();
        parser.SkipWs();
        if (!parser.Done)
        {
            throw new FormatException("trailing data");
        }
        return obj;
    }

    public static string FormatTenths(double value)
    {
        var tenths = (long)Math.Round(value * 10.0, MidpointRounding.AwayFromZero);
        var sign = tenths < 0 ? "-" : "";
        var absolute = Math.Abs(tenths);
        return sign + (absolute / 10).ToString(CultureInfo.InvariantCulture) + "." + (absolute % 10).ToString(CultureInfo.InvariantCulture);
    }

    private static string Format(object? value) => value switch
    {
        null => "null",
        bool b => b ? "true" : "false",
        int i => i.ToString(CultureInfo.InvariantCulture),
        long l => l.ToString(CultureInfo.InvariantCulture),
        double d => FormatTenths(d),
        float f => FormatTenths(f),
        string s => "\"" + Escape(s) + "\"",
        _ => throw new ArgumentException("unsupported json value"),
    };

    private static string Escape(string value)
    {
        var builder = new StringBuilder(value.Length);
        foreach (var ch in value)
        {
            switch (ch)
            {
                case '\\':
                    builder.Append("\\\\");
                    break;
                case '"':
                    builder.Append("\\\"");
                    break;
                case '\n':
                    builder.Append("\\n");
                    break;
                case '\r':
                    builder.Append("\\r");
                    break;
                case '\t':
                    builder.Append("\\t");
                    break;
                default:
                    if (ch < 0x20)
                    {
                        builder.Append("\\u");
                        builder.Append(((int)ch).ToString("x4", CultureInfo.InvariantCulture));
                    }
                    else
                    {
                        builder.Append(ch);
                    }
                    break;
            }
        }
        return builder.ToString();
    }

    private sealed class Parser
    {
        private readonly string _text;
        private int _index;

        public Parser(string text) => _text = text;

        public bool Done => _index >= _text.Length;

        public Dictionary<string, JsonValue> ParseObject()
        {
            SkipWs();
            Expect('{');
            var map = new Dictionary<string, JsonValue>();
            SkipWs();
            if (Peek('}'))
            {
                _index++;
                return map;
            }
            while (true)
            {
                SkipWs();
                var key = ParseString();
                SkipWs();
                Expect(':');
                SkipWs();
                map[key] = ParseValue();
                SkipWs();
                if (Peek('}'))
                {
                    _index++;
                    return map;
                }
                Expect(',');
            }
        }

        public void SkipWs()
        {
            while (_index < _text.Length && char.IsWhiteSpace(_text[_index]))
            {
                _index++;
            }
        }

        private JsonValue ParseValue()
        {
            if (_index >= _text.Length)
            {
                throw new FormatException("unexpected end");
            }
            var ch = _text[_index];
            if (ch == '"')
            {
                return new JsonValue.JsonString(ParseString());
            }
            if (ch == 't' || ch == 'f')
            {
                return new JsonValue.JsonBool(ParseLiteral());
            }
            if (ch == '-' || char.IsDigit(ch))
            {
                return ParseNumber();
            }
            throw new FormatException("bad value");
        }

        private string ParseString()
        {
            Expect('"');
            var builder = new StringBuilder();
            while (_index < _text.Length)
            {
                var ch = _text[_index++];
                if (ch == '"')
                {
                    return builder.ToString();
                }
                if (ch != '\\')
                {
                    builder.Append(ch);
                    continue;
                }
                if (_index >= _text.Length)
                {
                    throw new FormatException("bad escape");
                }
                var esc = _text[_index++];
                builder.Append(esc switch
                {
                    '"' => '"',
                    '\\' => '\\',
                    '/' => '/',
                    'n' => '\n',
                    'r' => '\r',
                    't' => '\t',
                    'u' => ParseHex4(),
                    _ => throw new FormatException("bad escape"),
                });
            }
            throw new FormatException("unterminated string");
        }

        private char ParseHex4()
        {
            if (_index + 4 > _text.Length)
            {
                throw new FormatException("bad unicode escape");
            }
            var hex = _text.Substring(_index, 4);
            _index += 4;
            return (char)int.Parse(hex, NumberStyles.HexNumber, CultureInfo.InvariantCulture);
        }

        private bool ParseLiteral()
        {
            if (_text.AsSpan(_index).StartsWith("true"))
            {
                _index += 4;
                return true;
            }
            if (_text.AsSpan(_index).StartsWith("false"))
            {
                _index += 5;
                return false;
            }
            throw new FormatException("bad literal");
        }

        private JsonValue ParseNumber()
        {
            var start = _index;
            if (Peek('-'))
            {
                _index++;
            }
            while (_index < _text.Length && char.IsDigit(_text[_index]))
            {
                _index++;
            }
            var isDecimal = false;
            if (Peek('.'))
            {
                isDecimal = true;
                _index++;
                while (_index < _text.Length && char.IsDigit(_text[_index]))
                {
                    _index++;
                }
            }
            var token = _text[start.._index];
            if (isDecimal)
            {
                return new JsonValue.JsonDecimal(double.Parse(token, CultureInfo.InvariantCulture));
            }
            return new JsonValue.JsonInt(long.Parse(token, CultureInfo.InvariantCulture));
        }

        private bool Peek(char ch) => _index < _text.Length && _text[_index] == ch;

        private void Expect(char ch)
        {
            if (!Peek(ch))
            {
                throw new FormatException($"expected '{ch}'");
            }
            _index++;
        }
    }
}
