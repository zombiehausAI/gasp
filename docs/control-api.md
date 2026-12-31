# gaspd control API (draft)

Separate from the public listener port. HTTP with JSON bodies; errors are `{"error": "..."}`.

## Transports

- **Unix socket** `$XDG_RUNTIME_DIR/gasp/control.sock`, directory mode 0700. Only the same user can
  open it, so no key is needed. A local UI uses this.
- **TCP**, off until `gaspd admin enable` (default 127.0.0.1:9697). Every request needs
  `X-Gasp-Key` or `Authorization: Bearer`, from localhost too. TLS is not implemented yet; if a
  certificate is configured, TCP stays off.

## Implemented

| Method and path | Body | Result |
|---|---|---|
| GET `/_gasp/health` | | No key needed |
| GET `/_gasp/whoami` | | `{gasp, version}` |
| GET `/v1/state` | | `{live, listeners, bitrate, mount, stationName, profile}` |
| POST `/v1/broadcast/start`, `/stop` | | state |
| GET `/v1/profile` | | Editable settings, named as in the profile file |
| PATCH `/v1/profile` | Any subset | Applied together or not at all |
| GET `/v1/events` | | Server-sent events: `state` on change, `levels` 10 times a second |

## To add

Stations, audio devices and routing, mixer and EQ, player and queue, library (paged), chat, requests,
history, reactions, polls, scheduler, AI DJ, relay, themes, assets and remote file browsing, plugins,
profiles, updates. The operations each screen needs are listed in `docs/ui-inventory/`.
