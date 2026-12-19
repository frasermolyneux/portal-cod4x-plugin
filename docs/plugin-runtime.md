# Plugin Runtime

## Local configuration

The runtime loads `portal-cod4x-plugin.config.json` during startup. Required fields:

- `ingestBaseUrl` (must use `https://`; other schemes are rejected before Portal I/O)
- `ingestSubscriptionKey`
- `gameServerId`

`gameType` selects the game (`CallOfDuty4x`); `refreshIntervalSeconds` controls active-ban
refresh (15-900, default 120). If the file is missing or invalid, the initial config load
is retried every 30 seconds.

Optional `agentName` is the **complete rendered bot prefix**, including its CoD colour
codes and brackets, supplied by the agent after resolving server-over-global settings.
The plugin trims outer whitespace and uses it verbatim, without adding brackets or colours.
Missing, null or blank values retain the legacy `^4[^1XI-BOT^4]^7` default. A configured
prefix must be valid native chat text (UTF-8, no double quotes or C0/DEL controls) and at
most 139 UTF-8 bytes, leaving room for the private marker and separator in the first fragment.

### Configured endpoint copy guard (0.4 and later)

The installer supplies `expectedBindIp` and `expectedListenPort` together for a static
IPv4 server. `expectedBindIp` must be a specific dotted-decimal IPv4 literal (no DNS,
wildcard, broadcast, leading-zero octets or outer whitespace); `expectedListenPort`
must be a JSON integer from 1 through 65535. If either key is present, both are required.
Malformed JSON or duplicate keys also fail closed. Older configs with neither key
remain compatible and explicitly report `endpointGuard=Unguarded`.

The plugin compares these values with **current**, unformatted `net_ip` and `net_port`
cvars at startup, on frames/callbacks, before Portal HTTP starts and after polling,
and before applying native rule commands. In the reference
[CoD4x host](https://github.com/callofduty4x/CoD4x_Server/blob/0223d6f330521abfd88690c46117fa9b7185b439/src/sys_net.c),
network initialization precedes plugin loading; normal console changes to these
latched cvars do not replace their current values until network restart. Missing,
non-numeric, wildcard or mismatched observations block all Portal event, rules and
active-ban HTTP work without unloading the plugin. Later matching values restore it.

Lockout cancels in-flight HTTP handles before responses can be applied, discards event
batches/queued triggers/continuations, suppresses cached Portal ban enforcement, and
logs unresolved rules work that may require cloud reconciliation. Already dispatched
outcomes are retained for retry after recovery; events observed while blocked are not
replayed. Admissions observed while blocked stay suppressed across later callbacks
until a genuine new admission; existing connection observation/deduplication markers
are preserved so recovery does not reuse an old event ID with a new payload.
Local server-originated bans, their RCON dump, startup chat and health remain
available. Auth ban hooks independently reread the current cvars even before the next frame.
An already-sent request or already-dispatched native effect cannot be undone.

`portalpluginhealth` reports `endpointGuard` (`Unguarded`, `Matched`, `InvalidConfig`,
`Unverifiable`, `Mismatch`, or `ConfigUnavailable`), `endpointGuardConfigured`,
`outboundBlocked`, expected IP/port, observed raw cvars and a failure reason.
Credentials and server identity are not hot-reloaded: changing the expected pair
requires regenerating the runtime config and a user-managed plugin/server reload.

### Credential rotation receipt (0.5 and later)

For a pending rotation the Agent may write `credentialRotationId`, a canonical lowercase
D-format UUID, to the main config with the replacement key. The loaded plugin sends it
as `X-Portal-Credential-Rotation-Id`, together with a fresh per-request
`X-Portal-Credential-Nonce`, on its ordinary ingest event requests. It does not
reload credentials or this ID from disk: the user must reload the plugin. A malformed
ID is reported as `credentialReceiptError` and cannot produce proof; it does not stop
otherwise valid legacy Portal traffic.

On an HTTPS request returning HTTP 202, the plugin accepts only a bounded JSON
`credentialReceipt` version 2 whose canonical server, dedicated subscription ID
`cod4x-server-<server UUID>`, rotation ID and nonce match the loaded operation and
current request, with a 64-lowercase-hex `receiptMac`. APIM computes that MAC only
after accepting the whole batch. The Agent must independently verify it with HMAC-SHA256
using the staged key's UTF-8 bytes over the UTF-8 message below, with no trailing newline:

```text
portal-cod4x-credential-receipt:v2
<gameServerId>
<subscriptionId>
<rotationId>
<nonce>
```

The plugin checks structure and correlation, not the MAC. Shared-key proof is not a
gateway-exclusive signature or protection from a compromised key holder. No key is
included in the health report or logs.

`portalpluginhealth` provides `credentialReceiptPresent` and `credentialReceiptVersion`;
when present it also provides `credentialReceiptServerId`, `credentialReceiptSubscriptionId`,
`credentialReceiptRotationId`, `credentialReceiptNonce` and `credentialReceiptMac` on
separate lines. Missing fields or `credentialReceiptPresent=false` mean no receipt.
Presence alone is not proof: the Agent must verify the MAC. The receipt is held in memory
only, reset on reload/config load or endpoint-guard loss, and obtained again only from a
successful request after recovery. Compare the receipt with the current operation, server,
subscription and newly rotated key; do not infer rotation success from an Agent probe or
from an old receipt. The endpoint guard status must be checked separately.

Missing rotation ID remains compatible and sends no extra header. Missing/invalid receipt,
network failure, an insecure HTTP URL or a blocked guard cannot prove rotation. The
nonce uses Windows BCrypt or Linux `getrandom` without blocking; if secure entropy is
unavailable, the plugin reports an error and sends neither correlation header. The
reference CoD4x host limits the combined content-length and custom headers to 511 bytes,
and its full request header to 1023 bytes. If either budget could be exceeded, the plugin
omits both correlation headers and reports an error.
The next normal server-status event can take at least 60 seconds; outages can delay proof
indefinitely, so retain the old key until the Agent obtains matching proof.

This is an **accidental-copy configuration safeguard**, not socket or cryptographic
attestation. It does not infer a public address through DNS, wildcard binding or NAT.
Repeated private addresses across hosts/containers, multihoming, trusted code forcing
cvars without rebinding, and the host's IPv4-unavailable/IPv6-only path can defeat a
cvar comparison. Such deployments need separate endpoint verification; do not label
this guard as proof of a physical listener.

## Startup broadcast behavior

When the plugin is loaded (`OnInit`), it sends a broadcast message to all players using CoD4x chat:

- Chat prefix: configured `agentName`, or `^4[^1XI-BOT^4]^7` for older configs
- Broadcast format: `<bot-prefix> Portal Plugin is online (version <version>)`
- Startup log format: `Portal Plugin is online (version <version>)`
- Target slot: `-1` (broadcast/all players)

Configuration is read before the startup broadcast. The startup message is generated by
`BuildOnlineBroadcastMessage` and dispatched by `InitializePlugin`.

## Local name refresh and private messages

For live updates, the agent writes an optional, non-sensitive sibling file
`portal-cod4x-plugin.agent-name.json` containing only `gameServerId` and `agentName`.
The plugin reads a valid name file before the startup broadcast, overriding the main
config's optional prefix, and checks it every 60 seconds thereafter. It does not reread or
rewrite the credential-bearing runtime config, server identity or in-flight requests.

Name updates require complete JSON no larger than 200 KiB, a matching `gameServerId` and
a present `agentName`. Sidecar reads are bounded before parsing on the game thread.
A missing file is normal for older agents and retains the current prefix; malformed,
unsafe, unreadable or wrong-server replacements retain the last good prefix and emit a
deduplicated diagnostic. Explicit null/blank values restore the legacy default.
Failed uploads should be retried: a bad name file cannot corrupt authentication, but
after restart the plugin falls back to the main config if the name file is invalid.
For custom runtime config paths, replace the `.config.json` (or `.json`) suffix with
`.agent-name.json` to locate its sibling name file.

Before every agent-managed load, restart or rollback, the agent must republish the
current effective name file even when its cached name is unchanged. A failed publication
must not load an old sidecar as the new effective name. Ordinary unmanaged restarts use
the latest valid persisted name file; the plugin does not invent freshness from timestamps.

Plugin-owned private replies (health guidance/denials and log-level responses) use
`^5(PM)^7 <bot-prefix> <message>`. Public startup messages use `<bot-prefix> <message>`.
The header is added to the complete logical message before safe byte splitting, so only
the first fragment has the bot prefix/PM marker; continuation fragments carry colour only.
Console/RCON logs and machine-readable health output retain their existing format.

Native rule-action chat is already prepared upstream. The executor leaves those fragments
unchanged: it does not add another bot prefix or PM marker. No new cvar, chat transport,
CoD4x handler ABI or rules protocol is required for local prefix configuration.

## CoD4x ABI wiring

The plugin exports:

- `OnInfoRequest(pluginInfo_t*)`
- `OnInit()`
- `OnFrame()`
- `OnClientAuthorized()`
- `OnTerminate()`

`OnInfoRequest` advertises handler compatibility `4.000` and plugin `major.minor` derived from build-time version settings.

`OnFrame` and `OnClientAuthorized` both pump runtime `TickPlugin` so name refresh and
existing ingest/rules/ban work can continue while the server is active.

## Ban diagnostics

The plugin registers two RCON ban-list commands at default power 30:

- `dumpbanlist` emits only server-originated bans waiting for the portal agent to import them.
- `dumpportalbanlist` emits every portal-synchronized ban currently held in the plugin's enforcement cache.

`dumpportalbanlist` renders one line per cached ban with its CoD4x player identifier and enforcement reason, followed by an `Active portal bans` count. Portal bans remain excluded from `dumpbanlist` so the agent cannot re-import portal-owned records as new server bans.

Portalplugin itself enforces synchronized bans through `OnPlayerGetBanStatus`,
`OnPlayerGotAuthInfo` and proactive drops after a successful active-ban refresh; this does not
require simplebanlist. `/active-bans` passes through Repository `AdminActionDto` records.
An active Portal profile ban matches either its CoD4x `player.guid` or its nonzero
decimal `player.steamId` (the nullable string `PlayerDto.SteamId`). Missing, null, blank
or zero Steam IDs do not match; malformed Steam IDs reject the refresh and retain the
previous cache. Player-ID-only bans and native server-originated bans keep their existing
behavior. Unban and agent reconciliation remain keyed by player ID: lifting one profile
does not remove a separate active profile ban sharing its Steam ID. Diagnostic dumps
retain their player-ID format.

The reference [CoD4x auth hook](https://github.com/callofduty4x/CoD4x_Server/blob/0223d6f330521abfd88690c46117fa9b7185b439/src/sv_client.c)
passes `steamidPending`, explicitly unverified in the callback declarations. The plugin
ignores that pointer for Steam matching and reads the client's verified `steamid` through
`Plugin_GetPlayerSteamID` instead. When the engine player ID is zero, the callback's
player-ID argument is also substituted with `steamidPending`; auth GUID matching therefore
reads `Plugin_GetPlayerID` from the same valid slot rather than trusting either callback
ID pointer. A missing/invalid client slot supplies no trusted identity for auth enforcement.
`OnPlayerGetBanStatus` uses `baninfo_t.steamid`, which
the engine populates from the verified identity. Enter-world, authorization and successful
refresh enforcement read live slot identities, not a previous occupant's cached Steam ID.
If Steam verification has not completed, existing player-ID behavior is preserved;
authorization enforces the Steam ban when that callback arrives with verified identity.
The reference [`SAPI_SetEmuClientData`](https://github.com/callofduty4x/CoD4x_Server/blob/0223d6f330521abfd88690c46117fa9b7185b439/src/sapi.c#L677-L697)
updates verified identities without dispatching authorization. `OnFrame`/`Tick` therefore
detects live player-ID/Steam-ID changes and enforces the existing cache on the next frame,
independently of callback delivery or API availability. Unchanged identities do not cause
repeated frame-triggered drop attempts; successful refreshes still enforce newly added bans.
Enter-world enforcement is independent of ingest configuration (`gameType` may be omitted
or blank while active-ban fetches default to `CallOfDuty4x`). No live-server installation
or settings changes were performed to validate this behavior.

The cache retains nullable `expires` UTC values (including zone-less SQL UTC date-times);
temporary entries stop enforcing locally at expiry even while refresh is offline. Permanent
null/omitted expiry stays permanent. Overlapping records for one GUID merge with permanent
taking precedence, otherwise the latest expiry, including across response pages.
Each Steam association retains its own expiry, so another record for the same profile
with a different Steam ID cannot extend an expired association.
Steam lookups use a reverse index of Steam ID to owning player GUIDs and individual
expiries, not a full-cache scan under the mutex. Both indexes are published together after
the final valid page; a player-ID unban removes only that owner's reverse associations.
An elapsed record cannot trigger a proactive drop. Malformed temporary expiry or a malformed
page rejects the refresh with a diagnostic and preserves the previous valid cache, rather than
turning the entry into a permanent ban or clearing valid bans.

New cloud records reach the cache on a successful configured refresh (15-900 seconds,
default 120), not instantaneously. Initial native DropPlayer dispatch does not prove that the
record has already propagated or that reconnect enforcement is confirmed. Existing records
and native server-originated bans remain separate and are not deleted by the rules cutover.

## Connection correlation

Observed player connections receive a UUID shared by their connect event and rules trigger.
Disconnect events include that UUID when the connection is known. A player already present
when the plugin loads, or carried across a map change without provable continuity, has a
null connection ID; the plugin logs the uncertainty and such a player must not be treated as
a fresh admission. An observed new connection receives a new UUID.

If a real IP arrives or changes after the connect event, the plugin emits a
`player-ip-resolved` event with a unique observation ID, the player GUID, slot and nullable connection ID.
Both event types include `connectionGeneration` (an unsigned 64-bit local generation),
`runtime` (actual loaded plugin ID/version/capabilities) and `rulesEvaluatedByPlugin: true`.
Connect and IP triggers reuse the corresponding event observation ID when emitted together.
The cloud owns durable deduplication of mirrored observations and later enrichment; the flag
is not permission to skip independent feature work. Status roster entries include the nullable
connection ID and generation, but a partial status snapshot cannot prove continuity across gaps.
The status queue reaches server-events, not the server agent: it is not a direct agent identity
handoff API. Source switches must retain unknown continuity unless independently established.
Status/disconnect metadata includes `snapshotId` (the existing message ID), `sequence` (the
existing sequence counter), `observedAtUtc` and `runtime.instanceId`/`runtime.startedAtUtc`
(the existing producer epoch/start). Status rows explicitly say Connected or Unknown;
only an observed disconnect with the exact runtime/connection/generation can tombstone a
binding. Unknown rows and missing rows never do. Status is produced every 60 seconds when
callbacks run, but delivery has no bounded worst case during backoff/offline periods, so use
observation time rather than receipt time for freshness.

## Universal rules adapter (0.3+, protocol 1)

The plugin is a trigger adapter and native executor, not a rules interpreter. Server-events
owns feature subscriptions, rule matching/order, action dependencies, persistent moderation
records, forum posts and durable continuation. There are no VPN/Siege-specific decision routes
or legacy-format fallback.

| Route (relative to `ingestBaseUrl`) | Request | Response |
|---|---|---|
| `POST /rules/evaluate` | Bare normalized trigger | `{protocolVersion:1, commands:[], executionIds:[]}` |
| `POST /rules/outcomes` | Bare correlated per-action result | Same envelope, including ready continuation commands |
| `POST /rules/poll` | Server, slot, GUID, connection ID/generation and unfinished `executionIds` | Same envelope |

Triggers use `player.connected` and `player.ip-resolved`, `protocolVersion: 1`,
`triggerOccurrenceId`, `observationId`, `occurredAtUtc`, `gameServerId`, `gameType`,
`playerGuid`, nullable `playerIpAddress`, optional `username` and the connection target.
Normalized game type is the actual host's `CallOfDuty4x`; legacy event/config strings remain
unchanged. Unknown connection continuity never sends a normalized evaluation with a null ID.
The runtime ID is `cod4x-plugin`, with `identityModel: PluginRuntimeGeneration` and a new
instance UUID per startup; its capabilities are exactly:

- `cod4x.player.drop` (`effect.type: DropPlayer`, `reason`)
- `cod4x.chat.public` (`effect.type: PublicMessage`, `message`)
- `cod4x.chat.private` (`effect.type: PrivateMessage`, `message`)
- `cod4x.chat.private.recipient` (message-only `recipientTarget`)
- `cod4x.chat.fragments` (already-prepared, independently claimed message fragments)

No native Ban/TempBan capability or native temporary-ban duration is advertised.
Observation needs no native effect. KickOnly uses DropPlayer; KickWithRecord, Ban and TempBan
require cloud-owned records (including expiry), existing active-ban synchronization where
applicable, and only the targeted native effect delegated to the plugin. Existing ban-cache
enforcement, admin action records and unrelated welcome behavior are unchanged.

Each command carries protocol version, `executionId`, `actionId`, `logicalEffectId`,
complete `correlation`, server/slot/GUID/connection ID/generation, UTC expiry, explicit
`mode: Enforce|DryRun` and a typed effect. Execution occurs only on the host callback thread,
after non-blocking HTTP completes. Every action rechecks the current target, live host GUID
and originating request IP revision. A synchronous native disconnect invalidates subsequent
targeted commands safely. No arbitrary server-command text is accepted.
The command runtime descriptor must match this plugin's executor ID, version, protocol,
instance ID, start time and identity model. Agent-observed connections cannot execute here;
plugin targets require a non-null generation. Trigger correlation must match the retained
observation before a new native effect is dispatched.
Command and portal-ban UTC expiry retain 100-nanosecond precision; nonzero precision beyond
seven fractional digits is rejected rather than rounded or truncated.

Only explicit Enforce dispatches native effects. DryRun reports `WouldExecute` with no drop
or chat; missing/unknown modes fail closed for native effects. Text must be nonempty,
at most 149 UTF-8 bytes for chat (256 for a drop reason) and contain no C0/DEL controls.
Chat also rejects malformed UTF-8 and double quotes, which cannot be represented safely
inside the native `h "..."` command envelope. Unsupported effects report
`SkippedUnsupported` without preventing other supported commands.

### Prepared fragments and independent recipients

The protocol remains version 1. Cloud producers must check the advertised capabilities
before sending new fields; an older runtime must be reported unsupported, never used as
a fallback recipient. A prepared fragment remains one `effect.message` with its own
`logicalEffectId`; the plugin does not split, truncate, render tokens or retry the whole
logical message. Optional `deliveryIdentity` carries a lowercase SHA-256 `parentLogicalEffectId`,
`recipientConnectionId`, `messageIndex` and `fragmentIndex`. Cloud claims own ordering,
pacing, expiry and partial/uncertain outcomes; commands in a response are invoked in order.

Only `PrivateMessage` accepts `recipientTarget`, containing `gameServerId`, the full
`runtime` descriptor, `playerGuid`, `slotId`, `connectionId` and a nonzero
`connectionGeneration`. The recipient must belong to this same server/runtime. The
top-level command target and correlation still describe the original triggering connection
and must match the retained request. The recipient's current GUID, connection ID and
generation are checked immediately before **each** native fragment. A disconnected or
replaced recipient is Stale; recipient metadata on moderation/public effects fails closed.
Ordinary private/public/drop commands still require the original trigger to be current,
including its IP revision. Recipient alerts alone do not require the trigger to remain
connected or bypass a protection kick.

Existing execution-ID continuation contexts survive a trigger disconnect; polls now also
carry the current `runtime` descriptor. Cloud validation must authorize independently
addressed recipient children using that same server/runtime and the original correlation,
not require the original trigger to remain online. A trigger not durably accepted before
disconnect cannot be recovered by local trigger retries. Restart/unload still loses local
continuation contexts, and their existing 15-minute retention is unchanged.

Native chat uses a 149-byte UTF-8 payload budget, **including** prefixes and carried colour
codes. Source evidence, without live gameplay/chat tests:
[CoD4x server revision 0223d6f](https://github.com/callofduty4x/CoD4x_Server/tree/0223d6f330521abfd88690c46117fa9b7185b439):
`src/plugin_exports.c:439` has a 256-byte `Plugin_ChatPrintf` buffer, but
`tools/cod4_dasm/src/_cg_servercmds_mp.asm:298-303` indexes the client command jump table
by the command byte; its `h` entry (104) at line 2457 selects the chat handler at line 1078.
That handler calls `I_strncpyz` with `0x96` (150 including NUL) at lines 1092-1100.
The client limit is therefore smaller than the native API buffer.
The host adapter prepends the trusted `0x15` literal-text framing byte, disabling client
localization before this copy. Without this framing, text matching a translation key can
expand before truncation even when the input contains no controls. This framing is removed
before the 149-byte display copy and uses one additional byte of the larger native buffer;
it is never accepted from user text or included in persisted message fragments. See
[`SEH_LocalizeTextMessage`](https://github.com/callofduty4x/CoD4x_Client_pub/blob/17182c7bf04b859dea5c0db4acdb0b83c28d6dd2/src/stringed_hooks.c#L175),
which starts with localization enabled and interprets byte 21 as disabling it.

Plugin-local announcements and command chat responses use the same byte budget in the
host adapter. Preparation validates the complete ordered list before producing fragments,
preserves whitespace and item order, prefers word boundaries, keeps UTF-8 scalars and
`^0`-`^9` colour codes atomic, and carries the active colour within the next fragment's budget.
Local native calls remain best-effort sequential dispatch, not durable delivery or receipt.

Results echo `gameServerId`, execution/action/logical-effect identity and the complete correlation, with an
actual UTC subsecond timestamp and detail. A cached dispatch retains its original timestamp on redelivery.
`Dispatched` means the native API was invoked, **not** confirmed Applied.
Expired/replaced connections report Stale, malformed commands report Failed when safely
correlatable, and malformed envelopes/identities are logged without dispatch.

The plugin retains at most 64 queued triggers, 64 continuation contexts and 1,000 pending
outcomes; overflow is logged. New commands are not executed when their outcome cannot be
retained. A separate cache reserves up to 1,000 unexpired dispatched logical-effect IDs
**before** calling native APIs. It does not evict live IDs to make room for another effect;
capacity exhaustion reports Failed instead of risking duplicate effects. Unsupported, failed
and DryRun actions do not consume native-effect deduplication capacity.

Outcome failures and malformed acknowledgements retry with the same payload. Polls resume
unfinished cloud work without keeping an HTTP request open; individual requests time out
after 10 seconds, polling retries after failure and continuation retention ends after
15 minutes with a reconciliation diagnostic. The cloud must never blindly redeliver an
ambiguous destructive effect. All buffers and the deduplication cache are memory-only:
unload/restart loses unacknowledged results, so exactly-once native execution is not promised.
`OnTerminate` releases in-flight requests and logs unresolved outcomes/continuations.

Evaluate replies may set `retryTrigger: true` (default false) when a provider failed before
durably starting a feature. Healthy commands and execution IDs are consumed immediately.
The plugin retries the identical original trigger after five seconds, retaining its occurrence,
timestamp and connection/IP snapshot; outcomes/polls never request a trigger retry.
Successful evaluate replies with false stop this recovery. Transport failures also retain
the original evaluate payload. Recovery expires 120 seconds after the original observation,
never extended by retries, or earlier on connection/IP invalidation, with an explicit diagnostic.
This is bounded delivery recovery, not a local feature cursor or rules interpreter.

## Coordinated installation and loaded-version proof

Source merges to main automatically build/tag release artifacts. Hold the breaking merge
until the coordinator confirms feature shutdown/reset and compatible cloud/APIM/agent
dependencies are ready. Keep converted features disabled throughout installation.

Use the existing agent installer and unchanged artifact names/paths. Record the exact
artifact semantic version, source commit, platform/architecture and SHA-256 of the extracted
DLL/SO. Ensure the old module is actually unloaded, replace the binary, then load it; a file
copy, release upload or successful best-effort unload alone is not installation evidence.
Verify the existing server-agent `IsCod4xPluginSourceEnabled` setting selects the intended
exclusive producer for connect/IP/status events. Loading the plugin does not itself switch
the agent source mode; an incorrect or unsynchronized transition can publish distinct
connection IDs from both producers. Refresh/restart the agent through its normal lifecycle
after changing its existing source-mode configuration, then verify the selected source before
re-enabling features.
Do not restart a game server or run production kicks/bans as validation without authorization.

Verify the actual loaded module with the existing plugin info mechanism and invoke
`portalpluginhealth` through the server console/RCON. Its output must show the expected exact
`pluginVersion`, `loadedConfig=true`, the correct `gameServerId`, and:

```text
rulesProtocolVersion=1 nativeCapabilities=cod4x.player.drop,cod4x.chat.public,cod4x.chat.private,cod4x.chat.private.recipient,cod4x.chat.fragments
```

Health also shows pending trigger/outcome/continuation counts. Confirm a fresh server status
with matching loaded `runtime.version`, protocol and capability metadata reaches cloud
consumers. Real host RCON output capture and loaded-module behavior require server validation;
unit tests and artifact hashes do not establish this. Recreate/re-enable rules only under the
coordinator's clean-slate rollout. Rollback requires matching cloud protocol and module versions;
the 0.3 plugin never interprets the old feature decision format.

## Version source

Version is sourced from `version.json` and injected by CMake into compile definitions:

- `PORTAL_COD4X_PLUGIN_VERSION`
- `PORTAL_COD4X_PLUGIN_VERSION_MAJOR`
- `PORTAL_COD4X_PLUGIN_VERSION_MINOR`

This ensures the online broadcast and plugin metadata remain consistent with the configured plugin build.
