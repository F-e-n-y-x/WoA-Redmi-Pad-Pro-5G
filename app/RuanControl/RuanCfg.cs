using System;
using System.Collections.Generic;

// ruan.cfg: key=value lines. Unknown keys, comments and blank lines are kept as-is.
public sealed class RuanCfg
{
    readonly List<string> lines = new();
    readonly string nl;

    public RuanCfg(string text)
    {
        text ??= "";
        nl = text.Contains("\r\n") || text.Length == 0 ? "\r\n" : "\n";
        lines.AddRange(text.Replace("\r\n", "\n").Split('\n'));
        if (lines.Count > 0 && lines[^1].Length == 0) lines.RemoveAt(lines.Count - 1);
    }

    int Find(string key)
    {
        for (int i = lines.Count - 1; i >= 0; i--) // last one wins, like most parsers
        {
            var l = lines[i].TrimStart();
            if (l.StartsWith("#") || l.StartsWith(";")) continue;
            int eq = l.IndexOf('=');
            if (eq > 0 && l[..eq].Trim().Equals(key, StringComparison.OrdinalIgnoreCase)) return i;
        }
        return -1;
    }

    public string Get(string key, string def = null)
    {
        int i = Find(key);
        return i < 0 ? def : lines[i][(lines[i].IndexOf('=') + 1)..].Trim();
    }

    public void Set(string key, string value)
    {
        int i = Find(key);
        if (i < 0) lines.Add(key + "=" + value); else lines[i] = key + "=" + value;
    }

    public override string ToString() => string.Join(nl, lines) + nl;
}
