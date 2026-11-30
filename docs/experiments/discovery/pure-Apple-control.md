# Stock native receiver withdrawal with AX211 isolated

Rechecked against original retained logs on2026-11-30. Receiver: stock native Mac,
macOS15.7.7 build24G720. Host AX211 Bluetooth was verified OFF. After old host
identities left and phone preparation completed, the original native user
sharingd was restarted once to establish a fresh collection. This was control
preparation, not a repair. No native receiver patch or keychain/IRK change was made.

The iPhone stayed unlocked, on its AirDrop sending list with Everyone10minutes,
Wi-Fi enabled but disconnected from the router. The native peer stayed unlocked
in Everyone mode. One ordered four-hash key group was observed in that process.

All times below are the native clock,2026-11-28 UTC+8:

| Time | Event |
| --- | --- |
|20:33:42.321 / .837|Initial snapshots of aliasA|
|20:38:16.125|ReplacementB Found; same ordered four-hash key asA, different address/tag|
|20:38:16.127|Bonjour receiver ready|
|20:38:43.860|OlderA Lost; no intervening Lost forB|
|20:38:43.861|Bonjour stop requested,1ms afterA Lost|
|20:43:04.305|B Lost after controlled phone Bluetooth shutdown for source attribution|

Overlap:27.735seconds. The user then reported that the phone's existing list
could no longer see the native Mac; no post-failure file was sent. Application
Service had separately logged ready, which did not establish usable discovery.

Attribution is controlled isolation and phone departure, not a phone-side transmit
trace. The receiver collection was not directly read. Callback/key replay assumes
no unlogged key mutation, whole-set reset or service-instance replacement. Initial
Everyone-branch messages were delayed and are not assigned to individual initial
callbacks solely by timestamp. Raw identities, addresses, tags and hash values
are intentionally absent. This reproduces the same receiver lifetime shape on
stock Apple devices; it does not explain every historical host failure.
