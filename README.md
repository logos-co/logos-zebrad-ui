# logos-zebrad-ui

`zebrad_ui` is the Zcash Zebra Node app. It manages the Zcash node (Zebra) that `zebrad_module`
runs in-process: start and stop it, watch it sync, change its settings, choose what it opens to
other programs, and read its log. Built on the Logos Design System, like the Monero node app it
is copied from.

```bash
nix build .#install        # -dev variant, for logos-standalone-app
nix build .#lgx
```

- **Status:** the state and last error, height against Zebra's estimate of the network tip with
  a progress bar, finalized height, peers, uptime, version and the cache directory. A node
  with fewer than three peers reads **Waiting for peers**: in testing, 4 of 18 starts held
  only 2 peers for 45 s to 5 min and synced at a crawl meanwhile. A node at the tip
  with no peer left reads **No peers**, not Synced.
- **Disk:** a mainnet node keeps the whole chain, about 300 GB, in its cache directory; the
  view says so before a mainnet start.
- **Settings**, per network, applied on the next start and locked while the node runs:
  cache directory, listen address, initial peers, log filter, and on regtest the miner address.
- **Open to other programs:** `exposeLightwalletd` and `exposeJsonRpc` are off by default.
  Turning one on goes through a warning first: the port has no TLS (and lightwalletd no
  authentication), and any program on this computer, or a web page in a browser on it, can
  reach it. The status card shows every port that is open. The wallet never needs them: it
  reaches the node over Logos IPC.

The view polls `status()` and the log tail every 2 s, and applies `zebradStateChanged` as it
arrives: the event marks state changes, while height and peers move between them. The settings
are read on the first poll, and again on each one until a read succeeds: the form waits for them.
So is the probe that asks `zebrad_module` whether it offers regtest, which the network picker
waits for. One read and one probe are out at a time, and a read's reply from before a switch of
network or a save is dropped, so a slow read can't reset the form. One save is out at a time,
and while it is the form, the network picker and Start wait for it, so its reply is always the
latest. A refused save wrote nothing (the module checks every setting before it stores any): the
form keeps what was typed and shows why. A save with no reply may have been stored or not, so
the settings are read again.

## Intents

The app **provides** `zcash.node.configure` (handoff). A request may carry
`{"network": "mainnet"}`; if the node is stopped the view switches to that network. A network the
module doesn't offer is a `bad_request`. The Zcash wallet's "Open Zcash Zebra Node…" sends it.
Until a status call has answered, the backend can't tell whether the node is stopped, so a
request for mainnet or testnet waits for one, 6 s at most, and is then answered as things stand;
one for regtest also waits for the probe that asks whether the module offers it. A request for
no network, or for one that is never offered, is answered at once. A status that hasn't replied
by then counts as one that failed: the module isn't answering, which the view treats as a stopped
node. A regtest request whose probe hasn't answered by then is `failed`, not a `bad_request`:
regtest may yet turn out to be offered. A request for another network waits for a save in
flight too, as the network can't be switched while it is out. It is `failed` if the save is still
out by then, or if the save fails: switching would clear the error and what was typed. A request still waiting when the app unloads is answered `failed`, as is one that
comes during the unload. The unload waits until `intents_module` has replied to the answer of
every request the backend took, or the call has timed out. Once it is done, a request is refused:
the host may tear the backend down before an answer could go out. Once the app unloads the
backend starts nothing new.

Only the backend answers it, when `intents_module` delivers it (`ZebradBackend::deliver`). The
view doesn't answer on Basecamp's QML path, so an app that asks from its view (`logos.request`)
gets no answer: ask from your backend. CI fails if the view asks or answers an intent itself.
The answer is sent once. If the call fails, or `intents_module` refuses it because it no longer
holds the delivery, the backend logs it and doesn't send it again.

`tests/intents.mjs` asks from another app's backend, `tests/fixtures/node_configure_requester`,
which `nix run .#ui-tests` installs beside this app. `nix flake check` (`intent-provider`)
checks that the backend module takes deliveries and that its `metadata.json` provides the intent.
`backend-tests` (`tests/backend`, in CI) builds `ZebradBackend` against fakes of the SDK the
builder generates and drives `deliver()`, with `intents_module` taking, failing and refusing the
answer, and with requests that come before a status or the regtest probe has answered or as the
app unloads, while answers are still out and after the unload is done. It also unloads with a
start or a stop still out and calls every slot after it, and checks that a failed first settings
read and a failed first probe are asked again, that one of each is out at a time and that a read's
reply from before a switch of network or a save is dropped.

## Backend

The backend runs as the core module `zebrad_ui_backend` (`"backend": "module"`), not in ui-host.
It keeps no files of its own: the node's settings and chain stay with `zebrad_module`.

## UI tests

`nix run .#ui-tests` runs `tests/*.mjs` in Basecamp: the backend loads as a core module
(`backend-module.mjs`), `zcash.node.configure` goes through `intents_module` (`intents.mjs`),
and at a phone's width nothing on the page passes the view's edge, the warning before a port
opens is a sheet, and the network picker is one in a phone-wide window (`narrow-width.mjs`).
