using System.Diagnostics;
using HostAgent.Core.Config;
using HostAgent.Core.Games;
using HostAgent.Win32;
using Microsoft.Win32;

namespace HostAgent.Signals;

/// <summary>
/// Finds a running game: any process whose exe lives under a Steam library's steamapps\common
/// (or a configured extra folder). Exe paths are cached per PID, so each scan only opens new processes.
/// </summary>
public sealed class GameDetector(ILogger<GameDetector> log)
{
    private readonly Dictionary<int, string?> _pathByPid = [];
    private IReadOnlyList<string> _folders = [];
    private HashSet<string> _ignore = new(StringComparer.OrdinalIgnoreCase);
    private DateTime _foldersLoadedAt = DateTime.MinValue;

    public IReadOnlyList<string> GameFolders => _folders;

    public void Configure(GamesSection games)
    {
        _ignore = new HashSet<string>(games.IgnoreExecutables, StringComparer.OrdinalIgnoreCase);
        var folders = new List<string>();
        var steam = Registry.GetValue(@"HKEY_CURRENT_USER\Software\Valve\Steam", "SteamPath", null) as string;
        if (!string.IsNullOrWhiteSpace(steam))
            folders.AddRange(SteamLibraries.FindGameFolders(Path.GetFullPath(steam)));
        folders.AddRange(games.ExtraGameFolders.Where(Directory.Exists).Select(Path.GetFullPath));
        _folders = folders.Distinct(StringComparer.OrdinalIgnoreCase).ToList();
        _foldersLoadedAt = DateTime.UtcNow;
        log.LogInformation("Game folders: {Folders}", string.Join(" | ", _folders));
    }

    /// <summary>Name of the first running game found, or null.</summary>
    public string? FindRunningGame(GamesSection games)
    {
        // Pick up newly added Steam libraries now and then.
        if (DateTime.UtcNow - _foldersLoadedAt > TimeSpan.FromMinutes(30)) Configure(games);
        if (_folders.Count == 0) return null;

        var processes = Process.GetProcesses();
        var alive = new HashSet<int>();
        string? found = null;
        try
        {
            foreach (var p in processes)
            {
                alive.Add(p.Id);
                if (found is not null) continue;
                if (!_pathByPid.TryGetValue(p.Id, out var path))
                {
                    path = Native.ProcessImagePath(p.Id);
                    _pathByPid[p.Id] = path;
                }
                if (path is null || _ignore.Contains(Path.GetFileName(path))) continue;
                found = SteamLibraries.GameNameFor(path, _folders);
            }
        }
        finally
        {
            foreach (var p in processes) p.Dispose();
        }

        // Forget exited PIDs so the cache stays small and reused PIDs get re-resolved.
        foreach (var pid in _pathByPid.Keys.Where(pid => !alive.Contains(pid)).ToList())
            _pathByPid.Remove(pid);

        return found;
    }

    public static bool IsProcessRunning(string name)
    {
        var processes = Process.GetProcessesByName(name);
        foreach (var p in processes) p.Dispose();
        return processes.Length > 0;
    }
}
