# Fan control — curves, NAS feed, HTTP API

The fans run **automatically** from three temperatures. The knob is a timed
manual override on top.

```
rack TMP117 ───────────────┐
NAS CPU package  ─ POST /nas ┼─► max(curves) ─► slew limiter ─► PWM (ganged hub)
NAS hottest NVMe ─ POST /nas ┘        ▲
                                 knob override (30 min)
```

## Curves

Defined in [`components/fan_curve/fan_curve.c`](../components/fan_curve/fan_curve.c).
Linear between points, clamped at the ends. The highest curve wins.

| Input | Floor | → | Full |
|---|---|---|---|
| Rack ambient (TMP117) | 25 °C → 20 % | 30 °C → 50 % | 35 °C → 100 % |
| NAS CPU package | 70 °C → 20 % | 80 °C → 60 % | 90 °C → 100 % |
| NAS NVMe composite (hottest drive) | 55 °C → 20 % | 65 °C → 60 % | 75 °C → 100 % |

Measured context (GMKtec G9 / N150, 2026-11): CPU throttles at ~94 °C; the
Samsung 970 EVO's limit is 85 °C and it reached 72 °C under sustained reads.

**Slew:** duty rises at up to 5 %/s and falls at 0.5 %/s, so a short CPU burst
spins the fans up quickly and they coast back down over ~2.5 min.

## Fail-safe rules

| Situation | Behaviour |
|---|---|
| Boot | 70 % until the first readings arrive, then ramps to the curve |
| Rack sensor read fails | that input counts as 70 % |
| NAS feed never reported since boot | NAS ignored (rack-only) |
| NAS feed reported, then silent > 30 s | that input counts as 70 % |
| NAS CPU ≥ 92 °C or NVMe ≥ 78 °C | any manual override is cancelled |
| No Wi-Fi configured | rack-only, no HTTP API |

## Knob

| Action | Effect |
|---|---|
| Turn | Manual override at ±5 %/detent, starting from the current duty. Lasts 30 min |
| Press (in auto) | Quiet override (0 %) for 30 min |
| Press (overridden) | Back to auto immediately |

The screen shows the mode line under the fan speed (`AUTO - NAS CPU`,
`MANUAL 29m`, …) and the NAS temps at the bottom (`NAS --` when the feed is
stale). Nothing is persisted: every boot starts in auto.

> 3.3 V PWM floor: 0 % still spins the NF-A4x20s at ~2760 RPM
> ([hardware.md](hardware.md)), so "quiet" means slowest, not off.

## Network setup

1. `cp sdkconfig.secrets.example sdkconfig.secrets` and fill in Wi-Fi SSID,
   password and `CONFIG_SPACELAB_API_TOKEN`.
2. The token must equal `fan_controller_api_token` in the spacelab repo's
   `nas/inventory/group_vars/all/local.yml`.
3. `rm -f sdkconfig && idf.py build flash` — defaults only apply when
   `sdkconfig` is regenerated.

The board joins as `spacelab-fan` (DHCP hostname + mDNS `spacelab-fan.local`).

## HTTP API

| Endpoint | Purpose |
|---|---|
| `GET /status` | JSON: rack, fan (duty, target, rpm, mode, src, override_s), nas (ok, cpu_c, nvme_c, age_s) |
| `GET /metrics` | Prometheus text, `spacelab_fan_*` gauges |
| `POST /nas` | NAS feed. Header `X-Fan-Token`, form body `cpu_c=68.0&nvme_c=62.0`. 204 on success, 401 bad token, 400 bad body |

Quick checks:

```bash
curl -s http://spacelab-fan.local/status | jq
curl -s http://spacelab-fan.local/metrics | grep -v '^#'
```

**Home Assistant history:** a REST sensor reading `/status` every 30 s gives
graphs with no extra infrastructure:

```yaml
rest:
  - resource: http://spacelab-fan.local/status
    scan_interval: 30
    sensor:
      - name: Rack fan duty
        value_template: "{{ value_json.fan.duty }}"
        unit_of_measurement: "%"
      - name: Rack temperature
        value_template: "{{ value_json.rack.temp_c }}"
        unit_of_measurement: "°C"
        device_class: temperature
      - name: Rack fan source
        value_template: "{{ value_json.fan.src }}"
```

## NAS side

`nas/roles/fan_feed` in the spacelab repo installs `fan-feed.service`, which
reads the coretemp package and every NVMe composite from hwmon and POSTs them
every 5 s. Logs: `journalctl -u fan-feed`.

## Tests

The curve/decision logic is pure C and tested on the host:

```bash
make -C test/host
```
