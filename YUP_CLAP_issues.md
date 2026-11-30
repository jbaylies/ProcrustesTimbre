# YUP CLAP wrapper issues

Issues in YUP's CLAP plugin client (`modules/yup_audio_plugin_client/clap/`)
found while building the sousastep plugins. Not reported upstream by pull
request: these go to the YUP developer on Discord. Highest priority first.

Found against YUP commit `f10c2e92` (v2.0.1-31, the commit ProcrustesTimbre
and RissetDrop pin). Each entry: what happens, how to reproduce, where in
YUP, what's confirmed and what's suspected, and a workaround.

---

## 1. Medium: state load doesn't ask the host to rescan parameter values

- **Status:** open. Upstream: not yet reported.
- **What:** clap-validator 0.4.1 fails three tests on Windows:
  `state-reproducibility-basic`, `state-reproducibility-binary` and
  `state-reproducibility-buffered`, each with *"After reloading the state,
  these parameter values changed without a rescan request"*, then lists every
  parameter the state restored (Gate -50.0 dB vs -85.0 dB, and so on).
- **Not plugin specific:** RissetDrop fails the same three tests with the same
  message. Both plugins restore their parameters in `loadStateFromDataTree()`
  with `setValueNotifyingHost()`, the usual YUP pattern.
- **Repro:** build any YUP plugin with parameters as CLAP, then
  `clap-validator.exe validate --only-failed <plugin>.clap` with
  clap-validator 0.4.1. The older clap-validator 0.3.2 (Linux) doesn't have
  this check, and the same ProcrustesTimbre build passes all its tests there.
- **Where:** `yup_audio_plugin_client_CLAP.cpp`, `extensionState.load`
  (around lines 1415-1469). It calls `loadStateFromMemory()`, restores the
  wrapper's bypass and returns, with no call to `hostParams->rescan()`. The
  only rescan path is `handleMainThreadNotifications()` (around line 2316),
  which runs when the processor posts a `ChangeDetails` with
  `parameterValuesChanged` and then only later, after
  `host->request_callback()` → `on_main_thread`.
- **Suggested fix:** `clap_plugin_state::load` runs on the main thread, where
  `clap_host_params::rescan` may be called. After a successful load, call
  `hostParams->rescan (host, CLAP_PARAM_RESCAN_VALUES)` directly (when
  `hostParams` and `rescan` are non-null), rather than relying on a
  deferred change notification.
- **Confirmed:** the failures, on both plugins; there is no rescan call in
  `extensionState.load`. **Suspected:** that the validator checks for the
  rescan before it services `request_callback`, so the deferred path (if
  setting parameters posts one at all) arrives too late.
- **Workaround:** none from the plugin side without patching YUP. Real
  hosts mostly re-read parameter values after loading state anyway, so the
  practical effect is likely limited to strict hosts and the validator.
- **Suggested Discord message:**
  > Hi! clap-validator 0.4.1 fails state-reproducibility-basic/binary/buffered
  > on YUP CLAP plugins (f10c2e92) with "parameter values changed without a
  > rescan request". `extensionState.load` in yup_audio_plugin_client_CLAP.cpp
  > loads the state but never calls `clap_host_params::rescan`; the only
  > rescan goes through request_callback later. Since state.load is on the
  > main thread, calling `hostParams->rescan (host, CLAP_PARAM_RESCAN_VALUES)`
  > right after a successful load should fix it. Repro: any plugin with
  > parameters (RissetDrop and ProcrustesTimbre both fail).
