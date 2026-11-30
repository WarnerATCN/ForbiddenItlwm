# Draft only: not posted

Yes—the fresh phone/native control had the same shape, including the same ordered
four-hash key. On the native clock(2026-11-28,UTC+8): replacementB Found at
20:38:16.125, olderA Lost at20:38:43.860, and Bonjour stop requested at20:38:43.861
(1ms later). B had no intervening Lost. Overlap was27.735s.

AX211 Bluetooth was already off and its identities had left before the fresh,
unmodified native sharingd process was started. The phone stayed unlocked on its
sending list, Everyone10minutes, Wi-Fi on but disconnected from the router; the
native peer stayed unlocked. Only one ordered key group was observed in that
fresh process. The user subsequently reported that the phone could no longer
see the native Mac. For source attribution, turning off only the phone's
Bluetooth was followed by B Lost at20:43:04.305.

This is controlled attribution and original callback/service logging, not a
phone-side on-air trace or a direct read of the native collection. The initial
Everyone-branch logs were delayed, so we do not pair those initial calls solely
by equal timestamps. We agree this supports a focused Apple Feedback report.

For current progress: our fork now preserves an experimental combined host
runtime-receiver compatibility and advertiser-ordering candidate. It has hardware
transfer/handoff evidence, but it is not proof of an advertiser-only fix and we
understand your preference not to patch sharingd here. No upstream receiver-patch
PR is being proposed. We also agree that the helper counters do not measure all
privacy rotations and that the available IRK counts did not establish a host-only
cause. The separate startup intermittent remains unexplained.
