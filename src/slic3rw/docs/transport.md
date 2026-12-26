# The transport

One program, one HTTP service, one port, bound to loopback. The workbench, every plugin panel,
pluginhost and the MCP layer are all clients of it. There is no second way in.

```
browser panel ──GET /p/<id>/** ──┐
                                ├─ HttpServer ──proxy──> pluginhost
pluginhost ─────POST /api/plugin/publish ─┘        (its own port)
workbench ──────GET /api/** ─────┘
CLI / MCP ──────same routes──────┘
```

## Identity

A token is the only identity: `token → owner`, where an owner is `core` or a plugin id. Tokens are
minted by the shell (`issue_token`) and handed out per consumer — the workbench gets a core token, a
panel gets its plugin's, pluginhost gets each plugin's. Tokens are not shared across boundaries and
are never forwarded: the proxy strips `token` from the query and swaps `Authorization` for the
plugin's own.

A token is read from four places, in this order: `?token=` (an `EventSource` cannot set a header, and
neither can the first document of a page), `Authorization: Bearer <token>`, `X-Xyz-Token`, and the
last space-separated segment of `User-Agent`. The last one is how the desktop shell authenticates the
webview without the page ever handling a token: the shell appends it to the webview's UA, so every
request the page makes — fetch, image, iframe, EventSource — carries it for free. That is also why the
UA path is the *last* resort: an explicit header always wins.

## Routes and who owns them

| Prefix | Owner | Reaches |
| --- | --- | --- |
| `/api/**` | core | shell APIs, the plugin publish gateway |
| `/p/<id>/**` | `<id>` | that plugin's routes, panel assets, proxied plugin API |
| `/mcp` | core | the MCP endpoint (reserved, not mounted yet) |
| everything else | nobody | the workbench bundle, served token-free from `web_root` |

`RouteTable::mount` is the only registration door, and it refuses a prefix that is not inside the
caller's own namespace, so a plugin cannot register `/api/...` or another plugin's `/p/...`.
Dispatch then re-checks the matched prefix against the caller's owner, and the rule is symmetric:
core does not inherit plugin routes either.

Anything outside `/api`, `/p` and `/mcp` is the workbench bundle: `GET /` is `index.html`, a path
without an extension falls back to `index.html` (the SPA's own client-side routes), and a missing
path *with* an extension is a plain 404 instead of a page. These files carry no token — a page
cannot set a header on its own first document, and the service only listens on loopback. Every
`/api`, `/p` and `/mcp` request still needs one.

The one documented exception is `/api/plugin/publish`, which accepts plugin tokens. It takes the
owner from the token — never from the request — and refuses any topic outside it.

| Attempt | Result |
| --- | --- |
| no token, or a token the shell never issued | 401 |
| plugin token on `/api/...` or another plugin's prefix | 403 |
| core token on `/p/<id>/...` | 403 |
| path no route claims | 404 |
| plugin service down behind a proxy | 502 |

Refusals happen in the pre-routing handler, before a request body is read. Every JSON body — success
or refusal — uses one envelope, so a client written against one endpoint reads them all:

```json
{"code":0,"msg":"ok","data":{...},"request_id":""}      // 200
{"code":403,"msg":"route '/api' belongs to 'core'…","data":{},"request_id":""}
```

`code` is `0` on success and otherwise mirrors the HTTP status. `data` is the endpoint's payload and
is always an object, so `b.data`, never `b` itself. This is the envelope the rest of the program (and
its frontend) already speaks, which is why the transport defines it rather than each handler.

## Events

`GET <prefix>/events` is server-sent events. Because it is mounted at `<prefix>/events` rather than
on the prefix itself, it sits beside an owner's routes instead of masking them.

- Subscribe with `?topics=/p/<id>/tick,/p/<id>/log`. Namespace prefixes ending in `/` cover their
  subtree; `*` is core-only. Asking for a topic outside your namespace is a 403, not a silent empty
  stream.
- Publishing is coalesced on a 100 ms tick, keyed by (topic, event): the newest payload wins. A hot
  topic therefore costs one frame per tick per subscriber, which is what keeps it inside the single
  connection a browser gives us.
- The server writes `: ping` every second when idle, so a dead peer is noticed and a blocked reader
  in a native client always returns to check its stop flag.
- `event.source` is the plugin id, because the topic carries it.

A stream that is being proxied is refused (`501`) rather than streamed: panels read the shell's
`/events`, and plugins publish through the gateway, so no request ever has to be held open
across the proxy.

## Limits we accept

- HTTP/1.1 allows six connections per origin, and a stream holds one. `sse_max_clients` defaults to
  16 and refuses with `503` beyond it; the practical cap for open panels on one browser is 6.
- A panel in an iframe cannot be stopped from clicking another panel's UI, because that is the
  browser's model, not ours. Data is protected by the token; visual click-jacking is not, and would
  need a second port per plugin if we ever host third-party panels.

## Two things worth knowing before touching this code

- `httplib`'s chunked provider must end with `sink.done(); return true;`. Returning `false` aborts
  the chunked body without a terminator: the client still receives every byte but reports a
  connection error, which is how the first version of the SSE probe "passed everything except the
  last frame".
- The proxy rewrites the path to `/p/<owner>/...` on the plugin's own port, so a plugin sees exactly
  the path layout it would have had inside the shell and its own route table rules apply unchanged.
