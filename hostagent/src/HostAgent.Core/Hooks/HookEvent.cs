using System.Collections;
using System.Globalization;

namespace HostAgent.Core.Hooks;

/// <summary>
/// The four moments Vibepollo tells us about, via commands configured in its web UI:
///   Global prep command  Do   -> start   (app launched for a client; APOLLO_APP_STATUS not set or STARTING)
///                        Undo -> stop    (app terminated; status TERMINATING)
///   Global state command Do   -> resume  (client reconnected to a running app; status RESUMING)
///                        Undo -> pause   (client disconnected, app keeps running; status PAUSING)
/// </summary>
public enum HookKind { Start, Stop, Resume, Pause }

/// <summary>A hook call from Vibepollo, as sent by `hostctl hook ...` to the agent.</summary>
public sealed record HookEvent
{
    public HookKind Kind { get; init; }
    public DateTimeOffset At { get; init; } = DateTimeOffset.UtcNow;
    public string? ClientName { get; init; }
    public string? ClientUuid { get; init; }
    public int? Width { get; init; }
    public int? Height { get; init; }
    public int? Fps { get; init; }
    public bool? Hdr { get; init; }
    public string? AppName { get; init; }
    public string? AppUuid { get; init; }
    public string? AppStatus { get; init; }

    /// <summary>Does this event mean a client is (now) watching the stream?</summary>
    public bool MeansStreamActive => Kind is HookKind.Start or HookKind.Resume;

    public static bool TryParseKind(string text, out HookKind kind) =>
        Enum.TryParse(text, ignoreCase: true, out kind) && Enum.IsDefined(kind);

    /// <summary>
    /// Build an event from the environment Vibepollo gives every command.
    /// Prefers APOLLO_* names and falls back to the SUNSHINE_* compatibility names.
    /// </summary>
    public static HookEvent FromEnvironment(HookKind kind, IDictionary env)
    {
        string? Get(string suffix)
        {
            foreach (var prefix in new[] { "APOLLO_", "SUNSHINE_" })
            {
                if (env[prefix + suffix] is string value && !string.IsNullOrWhiteSpace(value))
                    return value.Trim();
            }
            return null;
        }

        static int? Int(string? s) =>
            int.TryParse(s, NumberStyles.Integer, CultureInfo.InvariantCulture, out var v) ? v : null;

        static bool? Bool(string? s) => s?.ToLowerInvariant() switch
        {
            "true" or "1" or "yes" => true,
            "false" or "0" or "no" => false,
            _ => null,
        };

        return new HookEvent
        {
            Kind = kind,
            ClientName = Get("CLIENT_NAME"),
            ClientUuid = Get("CLIENT_UUID"),
            Width = Int(Get("CLIENT_WIDTH")),
            Height = Int(Get("CLIENT_HEIGHT")),
            Fps = Int(Get("CLIENT_FPS")),
            Hdr = Bool(Get("CLIENT_HDR")),
            AppName = Get("APP_NAME"),
            AppUuid = Get("APP_UUID"),
            AppStatus = Get("APP_STATUS"),
        };
    }
}
