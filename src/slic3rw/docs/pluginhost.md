# pluginhost

One process that hosts every out-of-process plugin. The shell never loads plugin code; `pluginhost`
does, and serves each plugin's routes under that plugin's own namespace.

```
panel (iframe /p/<id>/)          shell (7788)                     pluginhost (own port)
        │  GET /p/<id>/api/...          │                                  │
        └───────────────────────────────►│ proxy, token swapped            │
                                         └──── GET /p/<id>/api/... ────────►│ dispatch by id
                                                                            ├─ plugin A routes
                                                                            └─ plugin B routes
plugin ── POST /api/plugin/publish ────────────────────────────────────────►│ host
                                         ◄── same request, plugin's token ──┘
```

## Why one host, not one process per plugin

Plugins share a geometry cache, a licence check and the shell connection; a process each would pay for
all of that once per plugin. The cost is a shared fate: a plugin that crashes takes its siblings with
it. That is accepted — these are vendor-supplied binaries, not a third-party marketplace — and the
shell's answer is to re-spawn the host and re-mount, not to lose the session.

## Lifecycle

1. The shell spawns `pluginhost --shell-port <port> --plugin <id>… ` with the shell's own port and the
   ids it wants hosted.
2. The host binds an OS-chosen loopback port and prints exactly one line on stdout:
   `{"ready":true,"port":8421}`. The shell reads that line, then mounts `/p/<id>/**` proxies at it.
   Nothing is guessed and no port file is left behind.
3. Every second the shell calls `GET /host/ping`. Five missed intervals and the host shuts its plugins
   down and exits — a crashed shell leaves nothing running, and a wedged plugin cannot hold the
   process open against its will.
4. The shell stops the host by calling `POST /host/shutdown`, which is also what the exit path uses, so
   plugins get a chance to flush what they were doing.

## Routing inside the host

The host dispatches purely by path: a request for `/p/<id>/**` may only reach plugin `<id>`'s route
table, and the host refuses `/p/<id>/…` when `<id>` is not a plugin it hosts. A plugin registers
routes through the same rule the shell uses — a mount outside its own id fails — so the shared process
does not weaken the namespace boundary, it only shares the thread pool.

## Tokens

Tokens stay per plugin, minted by the shell and handed to the host at startup, which passes each one to
its plugin when it loads it.

- Shell → plugin (proxied request): the caller's token is replaced by that plugin's token.
- Plugin → shell (`/api/plugin/publish`, and any other core route it is allowed to call): it presents
  its own token, so the shell derives the owner from the token and refuses any topic or route outside
  that namespace.
- The shell's user-facing token never enters `pluginhost`, and a plugin never sees another plugin's
  token.

## What a plugin is

A shared library (`<id>.dll` / `lib<id>.so`) exporting one C entry point that hands the host a table of
routes and an event sink. Closed-source is normal: the ABI is the only thing that has to be stable.
The host loads them at startup in the order the shell listed, and a plugin whose load fails is skipped
and reported to the shell as `plugin_unavailable` rather than taking the host down.

## Failure modes

| Situation | What happens |
| --- | --- |
| plugin throws / crashes | host dies, shell restarts it, panels get a reconnect and a `pluginhost_restarted` event |
| host not up yet | shell answers the proxy with `503` and the reason, never a hang |
| plugin not hosted | `404` from the host, surfaced as such by the proxy |
| request outside its namespace | `403`, both in the host and again in the shell |
| shell gone | host exits within five ping intervals |
| plugin holds a long stream | streams are the shell's `/p/<id>/events`, not the host's, so a restart does not leave a half-open socket behind |

## Not decided here

Whether a plugin gets its own thread per request or shares the host's pool, and whether hot reload is
worth it. Both are the host's business and neither changes the contract above.
