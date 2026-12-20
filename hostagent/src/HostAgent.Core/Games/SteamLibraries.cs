using System.Text.RegularExpressions;

namespace HostAgent.Core.Games;

/// <summary>Reads Steam's library list so any .exe under steamapps\common counts as a game.</summary>
public static partial class SteamLibraries
{
    [GeneratedRegex("\"path\"\\s+\"(?<p>[^\"]+)\"")]
    private static partial Regex PathEntry();

    /// <summary>Library root folders listed in libraryfolders.vdf (VDF escapes backslashes as \\).</summary>
    public static IReadOnlyList<string> ParseLibraryFolders(string vdfText) =>
        PathEntry().Matches(vdfText)
            .Select(m => m.Groups["p"].Value.Replace(@"\\", @"\"))
            .Distinct(StringComparer.OrdinalIgnoreCase)
            .ToList();

    /// <summary>The steamapps\common folder of every library under the given Steam install.</summary>
    public static IReadOnlyList<string> FindGameFolders(string steamInstallPath)
    {
        var roots = new List<string> { steamInstallPath };
        var vdf = Path.Combine(steamInstallPath, "steamapps", "libraryfolders.vdf");
        if (File.Exists(vdf))
            roots.AddRange(ParseLibraryFolders(File.ReadAllText(vdf)));

        return roots
            .Select(r => Path.GetFullPath(Path.Combine(r, "steamapps", "common")))
            .Distinct(StringComparer.OrdinalIgnoreCase)
            .Where(Directory.Exists)
            .ToList();
    }

    /// <summary>
    /// If exePath is inside one of the game folders, return the game's folder name
    /// (e.g. "Call of Duty Black Ops III"); otherwise null.
    /// </summary>
    public static string? GameNameFor(string exePath, IEnumerable<string> gameFolders)
    {
        foreach (var folder in gameFolders)
        {
            var prefix = folder.TrimEnd('\\') + "\\";
            if (!exePath.StartsWith(prefix, StringComparison.OrdinalIgnoreCase)) continue;
            var rest = exePath[prefix.Length..];
            var slash = rest.IndexOf('\\');
            return slash > 0 ? rest[..slash] : Path.GetFileNameWithoutExtension(rest);
        }
        return null;
    }
}
