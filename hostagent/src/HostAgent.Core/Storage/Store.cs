using System.Globalization;
using HostAgent.Core.Hooks;
using HostAgent.Core.State;
using HostAgent.Core.Telemetry;
using Microsoft.Data.Sqlite;

namespace HostAgent.Core.Storage;

/// <summary>
/// SQLite storage. One connection, used from one writer at a time (guarded by a lock).
/// Tables:
///   samples        raw readings (kept telemetry.rawRetentionHours)
///   samples_1m     1-minute averages (kept telemetry.minuteRetentionDays)
///   energy_daily   Wh per local day and state, kept forever (tiny)
///   state_changes  every state transition with a reason
///   sessions       one row per Vibepollo app session (start..stop), with client and energy
///   hook_events    raw hook calls, for debugging the Vibepollo wiring
/// Timestamps are Unix milliseconds (UTC).
/// </summary>
public sealed class Store : IDisposable
{
    private readonly SqliteConnection _db;
    private readonly Lock _gate = new();

    public Store(string databasePath)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(databasePath)!);
        _db = new SqliteConnection(new SqliteConnectionStringBuilder
        {
            DataSource = databasePath,
            Pooling = false,
        }.ToString());
        _db.Open();
        Exec("PRAGMA journal_mode=WAL; PRAGMA synchronous=NORMAL; PRAGMA cache_size=-512;");
        Migrate();
    }

    private void Migrate() => Exec("""
        CREATE TABLE IF NOT EXISTS samples(
            ts INTEGER NOT NULL, state TEXT NOT NULL,
            cpu_w REAL, gpu_w REAL, cpu_load REAL, gpu_load REAL, cpu_temp REAL, gpu_temp REAL, ram_used_mb REAL,
            self_cpu REAL, self_ram_mb REAL, interval_s REAL, energy_wh REAL);
        CREATE INDEX IF NOT EXISTS ix_samples_ts ON samples(ts);

        CREATE TABLE IF NOT EXISTS samples_1m(
            ts INTEGER PRIMARY KEY, state TEXT,
            cpu_w REAL, gpu_w REAL, cpu_load REAL, gpu_load REAL, cpu_temp REAL, gpu_temp REAL, ram_used_mb REAL,
            energy_wh REAL);

        CREATE TABLE IF NOT EXISTS energy_daily(
            day TEXT NOT NULL, state TEXT NOT NULL, energy_wh REAL NOT NULL DEFAULT 0, seconds REAL NOT NULL DEFAULT 0,
            PRIMARY KEY(day, state));

        CREATE TABLE IF NOT EXISTS state_changes(ts INTEGER NOT NULL, state TEXT NOT NULL, reason TEXT);
        CREATE INDEX IF NOT EXISTS ix_state_changes_ts ON state_changes(ts);

        CREATE TABLE IF NOT EXISTS sessions(
            id INTEGER PRIMARY KEY AUTOINCREMENT, started INTEGER NOT NULL, ended INTEGER,
            client_name TEXT, client_uuid TEXT, width INTEGER, height INTEGER, fps INTEGER, hdr INTEGER,
            app_name TEXT, energy_wh REAL NOT NULL DEFAULT 0);

        CREATE TABLE IF NOT EXISTS hook_events(
            ts INTEGER NOT NULL, kind TEXT NOT NULL, client_name TEXT, app_name TEXT, app_status TEXT,
            width INTEGER, height INTEGER, fps INTEGER, hdr INTEGER);

        CREATE TABLE IF NOT EXISTS meta(key TEXT PRIMARY KEY, value TEXT);
        """);

    // ---------- writes ----------

    public void AddSample(Sample s)
    {
        lock (_gate)
        {
            using var tx = _db.BeginTransaction();
            Exec("""
                INSERT INTO samples(ts, state, cpu_w, gpu_w, cpu_load, gpu_load, cpu_temp, gpu_temp, ram_used_mb,
                                    self_cpu, self_ram_mb, interval_s, energy_wh)
                VALUES($ts, $state, $cw, $gw, $cl, $gl, $ct, $gt, $ram, $scpu, $sram, $int, $wh)
                """,
                ("$ts", s.At.ToUnixTimeMilliseconds()), ("$state", s.State.ToString()),
                ("$cw", s.Sensors.CpuWatts), ("$gw", s.Sensors.GpuWatts),
                ("$cl", s.Sensors.CpuLoad), ("$gl", s.Sensors.GpuLoad),
                ("$ct", s.Sensors.CpuTempC), ("$gt", s.Sensors.GpuTempC), ("$ram", s.Sensors.RamUsedMb),
                ("$scpu", s.Self.CpuPercent), ("$sram", s.Self.WorkingSetMb),
                ("$int", s.IntervalSeconds), ("$wh", s.EnergyWh));

            var day = s.At.ToLocalTime().ToString("yyyy-MM-dd", CultureInfo.InvariantCulture);
            Exec("""
                INSERT INTO energy_daily(day, state, energy_wh, seconds) VALUES($day, $state, $wh, $sec)
                ON CONFLICT(day, state) DO UPDATE SET energy_wh = energy_wh + $wh, seconds = seconds + $sec
                """,
                ("$day", day), ("$state", s.State.ToString()), ("$wh", s.EnergyWh ?? 0), ("$sec", s.IntervalSeconds));

            if (s.EnergyWh is > 0)
                Exec("UPDATE sessions SET energy_wh = energy_wh + $wh WHERE ended IS NULL", ("$wh", s.EnergyWh));

            tx.Commit();
        }
    }

    public void AddStateChange(DateTimeOffset at, HostState state, string reason)
    {
        lock (_gate)
            Exec("INSERT INTO state_changes(ts, state, reason) VALUES($ts, $s, $r)",
                ("$ts", at.ToUnixTimeMilliseconds()), ("$s", state.ToString()), ("$r", reason));
    }

    public void AddHookEvent(HookEvent e)
    {
        lock (_gate)
        {
            using var tx = _db.BeginTransaction();
            var ts = e.At.ToUnixTimeMilliseconds();
            Exec("""
                INSERT INTO hook_events(ts, kind, client_name, app_name, app_status, width, height, fps, hdr)
                VALUES($ts, $k, $c, $a, $st, $w, $h, $f, $hdr)
                """,
                ("$ts", ts), ("$k", e.Kind.ToString()), ("$c", e.ClientName), ("$a", e.AppName), ("$st", e.AppStatus),
                ("$w", e.Width), ("$h", e.Height), ("$f", e.Fps), ("$hdr", e.Hdr is null ? null : e.Hdr.Value ? 1 : 0));

            if (e.Kind == HookKind.Start)
            {
                Exec("UPDATE sessions SET ended = $ts WHERE ended IS NULL", ("$ts", ts));
                Exec("""
                    INSERT INTO sessions(started, client_name, client_uuid, width, height, fps, hdr, app_name)
                    VALUES($ts, $c, $u, $w, $h, $f, $hdr, $a)
                    """,
                    ("$ts", ts), ("$c", e.ClientName), ("$u", e.ClientUuid), ("$w", e.Width), ("$h", e.Height),
                    ("$f", e.Fps), ("$hdr", e.Hdr is null ? null : e.Hdr.Value ? 1 : 0), ("$a", e.AppName));
            }
            else if (e.Kind == HookKind.Stop)
            {
                Exec("UPDATE sessions SET ended = $ts WHERE ended IS NULL", ("$ts", ts));
            }
            tx.Commit();
        }
    }

    /// <summary>Close any session left open (agent restarted, or the stream host died without an undo hook).</summary>
    public void CloseOpenSessions(DateTimeOffset at)
    {
        lock (_gate)
            Exec("UPDATE sessions SET ended = $ts WHERE ended IS NULL", ("$ts", at.ToUnixTimeMilliseconds()));
    }

    /// <summary>Average raw samples into 1-minute rows (for finished minutes only), then apply retention.</summary>
    public void RollupAndPrune(DateTimeOffset now, int rawRetentionHours, int minuteRetentionDays)
    {
        lock (_gate)
        {
            using var tx = _db.BeginTransaction();
            var currentMinute = now.ToUnixTimeMilliseconds() / 60000 * 60000;
            Exec("""
                INSERT OR REPLACE INTO samples_1m(ts, state, cpu_w, gpu_w, cpu_load, gpu_load, cpu_temp, gpu_temp, ram_used_mb, energy_wh)
                SELECT (ts / 60000) * 60000 AS minute,
                       (SELECT s2.state FROM samples s2 WHERE s2.ts / 60000 = samples.ts / 60000
                        GROUP BY s2.state ORDER BY COUNT(*) DESC LIMIT 1),
                       AVG(cpu_w), AVG(gpu_w), AVG(cpu_load), AVG(gpu_load), AVG(cpu_temp), AVG(gpu_temp), AVG(ram_used_mb),
                       SUM(energy_wh)
                FROM samples
                WHERE ts >= COALESCE((SELECT CAST(value AS INTEGER) FROM meta WHERE key = 'rolled_until'), 0)
                  AND ts < $cur
                GROUP BY ts / 60000
                """, ("$cur", currentMinute));
            Exec("INSERT OR REPLACE INTO meta(key, value) VALUES('rolled_until', $cur)", ("$cur", currentMinute));
            Exec("DELETE FROM samples WHERE ts < $cut",
                ("$cut", now.AddHours(-rawRetentionHours).ToUnixTimeMilliseconds()));
            Exec("DELETE FROM samples_1m WHERE ts < $cut",
                ("$cut", now.AddDays(-minuteRetentionDays).ToUnixTimeMilliseconds()));
            Exec("DELETE FROM hook_events WHERE ts < $cut",
                ("$cut", now.AddDays(-minuteRetentionDays).ToUnixTimeMilliseconds()));
            tx.Commit();
        }
    }

    // ---------- reads ----------

    public sealed record SeriesPoint(long Ts, string State, double? CpuW, double? GpuW, double? CpuLoad,
        double? GpuLoad, double? CpuTemp, double? GpuTemp);

    /// <summary>Raw samples for short ranges (up to the raw retention), 1-minute averages for longer ones.</summary>
    public List<SeriesPoint> Series(DateTimeOffset from, bool useMinuteTable)
    {
        var table = useMinuteTable ? "samples_1m" : "samples";
        lock (_gate)
            return Query($"""
                SELECT ts, state, cpu_w, gpu_w, cpu_load, gpu_load, cpu_temp, gpu_temp
                FROM {table} WHERE ts >= $from ORDER BY ts
                """,
                r => new SeriesPoint(r.GetInt64(0), r.IsDBNull(1) ? "" : r.GetString(1), N(r, 2), N(r, 3), N(r, 4),
                    N(r, 5), N(r, 6), N(r, 7)),
                ("$from", from.ToUnixTimeMilliseconds()));
    }

    public sealed record EnergyRow(string Day, string State, double EnergyWh, double Hours);

    public List<EnergyRow> EnergyByDay(int days)
    {
        var since = DateTime.Now.Date.AddDays(-(days - 1)).ToString("yyyy-MM-dd", CultureInfo.InvariantCulture);
        lock (_gate)
            return Query("SELECT day, state, energy_wh, seconds FROM energy_daily WHERE day >= $d ORDER BY day, state",
                r => new EnergyRow(r.GetString(0), r.GetString(1), r.GetDouble(2), r.GetDouble(3) / 3600.0),
                ("$d", since));
    }

    public sealed record StateChangeRow(long Ts, string State, string? Reason);

    public List<StateChangeRow> RecentStateChanges(int limit)
    {
        lock (_gate)
            return Query("SELECT ts, state, reason FROM state_changes ORDER BY ts DESC LIMIT $n",
                r => new StateChangeRow(r.GetInt64(0), r.GetString(1), r.IsDBNull(2) ? null : r.GetString(2)),
                ("$n", limit));
    }

    public sealed record SessionRow(long Id, long Started, long? Ended, string? Client, string? App,
        int? Width, int? Height, int? Fps, bool? Hdr, double EnergyWh);

    public List<SessionRow> RecentSessions(int limit)
    {
        lock (_gate)
            return Query("""
                SELECT id, started, ended, client_name, app_name, width, height, fps, hdr, energy_wh
                FROM sessions ORDER BY started DESC LIMIT $n
                """,
                r => new SessionRow(r.GetInt64(0), r.GetInt64(1), r.IsDBNull(2) ? null : r.GetInt64(2),
                    S(r, 3), S(r, 4), I(r, 5), I(r, 6), I(r, 7), r.IsDBNull(8) ? null : r.GetInt64(8) == 1,
                    r.GetDouble(9)),
                ("$n", limit));
    }

    // ---------- helpers ----------

    private static double? N(SqliteDataReader r, int i) => r.IsDBNull(i) ? null : r.GetDouble(i);
    private static string? S(SqliteDataReader r, int i) => r.IsDBNull(i) ? null : r.GetString(i);
    private static int? I(SqliteDataReader r, int i) => r.IsDBNull(i) ? null : r.GetInt32(i);

    private void Exec(string sql, params (string Name, object? Value)[] args)
    {
        using var cmd = _db.CreateCommand();
        cmd.CommandText = sql;
        foreach (var (name, value) in args) cmd.Parameters.AddWithValue(name, value ?? DBNull.Value);
        cmd.ExecuteNonQuery();
    }

    private List<T> Query<T>(string sql, Func<SqliteDataReader, T> map, params (string Name, object? Value)[] args)
    {
        using var cmd = _db.CreateCommand();
        cmd.CommandText = sql;
        foreach (var (name, value) in args) cmd.Parameters.AddWithValue(name, value ?? DBNull.Value);
        using var reader = cmd.ExecuteReader();
        var list = new List<T>();
        while (reader.Read()) list.Add(map(reader));
        return list;
    }

    public void Dispose() => _db.Dispose();
}
