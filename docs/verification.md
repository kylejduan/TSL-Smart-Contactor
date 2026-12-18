# Software verification

Public verification records contain reproducible commands, synthetic test
coverage, SDK/dependency versions and limitations. Installation logs, exact trip
or charging times, VINs, coordinates, addresses, MACs and transaction identifiers
must stay in ignored local storage. Never publish a live status export unchanged.

## Reproducible offline checks

```sh
cmake -S tests -B build-host -G Ninja
cmake --build build-host
ctest --test-dir build-host --output-on-failure
.venv/bin/python -m unittest discover -s tests -p 'test_*.py' -v
node --check main/app.js
python3 tools/check_public_tree.py --history
cd tests/browser
npm ci
npx playwright install --with-deps chromium
npm test
```

The native suite links production policy, parser, HTTP decoder, Fleet client,
refresh journal, budget and session code. ASan/UBSan are enabled by default.
Coverage includes boot/inhibition, HOME/AWAY hysteresis, source-based leases,
duplicate/order/generation rejection, clock jumps, sleeping-home ceilings,
override/dwell behavior, HTTP framing/errors, refresh recovery, corruption,
secret redaction and configuration validation. Separate relay diagnostic tests
cover one-shot operation and host restoration. Python tests cover provisioning,
OAuth redirect/state validation, recovery and bounded local observation. Browser
scenarios use synthetic responses and never issue Tesla requests.

On Linux/WSL with GCC or Clang, CTest also compiles the unchanged production
`main/app.cpp`, decision-storage worker and board adapter against test-only SDK declarations. Forty-one
separate-process scenarios exercise boot/inhibition, startup failures, failed
queue creation and overflow, GPIO errors, blocked-I/O lease expiry, immediate OFF
with late requests, control deadline and watchdog-feed failures, and recoverable
allocation errors. GPIO commands and state publication are checked before every
watchdog feed. A failed queue initialization must stay faulted/OFF without passing
a null handle into the SDK. These tests use a synthetic clock, GPIO and storage;
they do not model FreeRTOS concurrency or measure actual watchdog reset timing,
radio behavior, contacts or flash writes. The test-only SDK headers never enter
the ESP32 build.

The integration endurance scenario runs 366 synthetic days with recurring Wi-Fi
and API outages, daily HOME/AWAY, sleeping intervals, refresh rotation and month
rollover. Report-profile cases separately test fixed sleep ceilings and spending
caps. All fixtures are synthetic; no paid requests or real credentials are needed.

## ESP32-S3 build

```sh
./tools/bootstrap.sh
export IDF_TOOLS_PATH="$PWD/.tools/toolchain"
. .tools/esp-idf/export.sh
idf.py set-target esp32s3
idf.py build
idf.py size
```

The released SDK is ESP-IDF v5.5.2 with its pinned commit/submodules and the checked
HTTPS allocation-cleanup patch. CMake rejects an unpatched SDK. Python and browser
dependencies are pinned in their requirement/lock files. CI builds production
and the separately selected relay bench target; CI never flashes hardware.
The application partition is 3 MiB. Inspect the size for the particular binary
being installed rather than reusing a historical installation hash or size.

## Verification limits

Outage-policy tests exercise the production `Policy` and entrypoint for retained
HOME through blocked/missing I/O, freshness expiry and clock discontinuities,
valid AWAY, local OFF/fault priority, TIMED_ON separation, saved HOME/AWAY restoration,
commit gating/corruption/power loss and watchdog/panic reset inhibition,
legacy padding migration and unchanged budget enforcement. Browser/recorder tests
check explicit opt-in and stale/retained status. These are synthetic tests;
building a new policy does not install it on a running controller.

Passing host tests or a build does not prove contactor state, receptacle voltage,
actual charging, startup behavior before firmware runs, real radio/DHCP behavior,
NVS endurance or recovery from a physical brownout. Keep per-installation results
locally and complete [bench acceptance](bench_checklist.md). No general physical
presence guarantee or indefinite unattended-operation guarantee is claimed.

## Hold-last software verification

The hold-last implementation passes all 39 CTest entries with ASan/UBSan: 127
policy/parser/client/reliability cases, nine bench-protocol cases and 37 production
control-entrypoint scenarios. The 55 Python tests and 15 synthetic browser
scenarios pass. The public-tree history guard and JavaScript syntax/diff checks
pass. The ESP32-S3 target builds with the pinned ESP-IDF v5.5.2; `idf.py size`
reports 1,034,143 bytes of image content (1,034,256 bytes in the padded binary),
within the 3 MiB application partition.
These are software checks, not live outage/power-recovery or electrical tests.
The policy must be explicitly selected after installing compatible firmware.


## Signed OTA software verification (0.2.0)

The application-only OTA implementation passes all 56 CTest entries with
ASan/UBSan: 133 core cases, nine bench-protocol cases, 40 production control
scenarios and 14 executions of the real OTA adapter with fake SDK flash/boot APIs.
The 66 Python tests and 18 synthetic browser scenarios pass. Tests cover bounded
sequential uploads, source/generation cancellation, OFF/dwell behavior, flash
write and ambiguous boot-selection failures, missing profiles, startup timeout,
update-task allocation failure and rollback requests. HTTP browser fixtures model
server responses; they do not substitute for an embedded HTTPS integration test.

Production and isolated bench targets compile with ESP-IDF v5.5.2 and esptool
4.12.0. The production image content is 1,054,583 bytes; SDK secure padding makes
the unsigned build 1,114,112 bytes, and the RSA-signed deployment image is
1,118,208 bytes, fitting either 3 MiB slot. Both builds leave hardware secure boot,
flash encryption and anti-rollback disabled. The SDK TLS cleanup checks still pass.

`python tools/test_signed_firmware.py --build build-ota` verifies signatures and
the exact migration layout using the actual build and ephemeral synthetic keys.
Wrong-key, modified, truncated and unsigned images are rejected. Verification
also checks that the SDK metadata-derived signature offset matches the signed
sector. Injected USB migration tests check protected backups, exact NVS/PHY
preservation, 4 KiB write boundaries and refusal of unsupported layouts/security.
The signing helpers never contact hardware or Tesla. CI runs the additional SDK
signing check after its production build.

These results do not establish hardware OTA readiness. The isolated first USB
migration, real authenticated wireless upload, interrupted transfer, pending-boot
reset/rollback, physical GPIO/COM–NO behavior and measured flash-load scheduling
remain manual checks in [ota.md](ota.md#verification). No firmware was installed,
relay energized, live API query made or billing setting changed by these checks.

## OTA startup allocation correction (0.2.1)

The Tesla worker's 64 KiB internal stack is now reserved before Wi-Fi/HTTPS
allocations fragment the heap. A production-entrypoint regression scenario
models a remaining 48 KiB contiguous block after networking starts, while keeping
total free memory separate from allocation feasibility. All 57 CTest entries
with ASan/UBSan and 66 Python tests pass. The ESP32-S3 production build and real
RSA signing/bundle checks pass with the same pinned SDK. Image content is
1,054,575 bytes; the signed image remains 1,118,208 bytes. The change does not
alter GPIO, authentication, configuration, polling or billing limits. Synthetic
allocation tests cannot measure actual RAM fragmentation or flash timing;
per-device integration results remain private.

## Token recovery stack and status headroom (0.2.2)

HTTP 401 recovery no longer nests the token refresh under the failed response's
frame. `FleetClient::fetch` owns one request/response and returns before
`refresh` runs; both are kept out of line, and the refresh form is URL-encoded in
place instead of through separate token and client-ID copies. With the pinned
ESP32-S3 compiler, the worst static Tesla-worker chain fell from 69,456 bytes
(above the 65,536-byte task stack) to 46,256 bytes, matching the proactive
refresh path. `tools/check_stack_budget.py` reads `-fstack-usage` output from the
production build and requires 16 KiB to remain for uninstrumented transport, TLS,
journal and parser callees; CI runs it after the production build.

`/api/status` also reports lowest and largest internal heap, free PSRAM, and the
lowest free stack of the Tesla worker and HTTPS server, so the margins can be
confirmed on a running device. The firmware confirmation now submits the
generation it displayed, and an ended session closes any open confirmation.

All 57 CTest entries with ASan/UBSan, 71 Python tests and 20 synthetic browser
scenarios pass. Static frame sums do not measure TLS or SDK callee depth; the
runtime stack fields are the on-device check.

## Transport diagnostics and bounded station recovery (0.2.3)

The production ESP-TLS request adapter is compiled unchanged into native tests
with synthetic SDK I/O. Scenarios distinguish DNS/connect and TLS timeouts,
certificate rejection, header/body write stalls, no response, partial responses
and socket errors, including uptime beyond signed 32-bit milliseconds. Diagnostic
fields contain fixed labels and numeric progress, never HTTP bodies or secrets.
The last transport failure remains available after later successful requests
within that boot; reboot clears this RAM-only context.

After three consecutive proven-unsent connection failures, recovery can clear
cached DNS on the TCP/IP thread and rejoin the saved Wi-Fi profile. Production
worker tests verify that the action is inhibited during OFF and OTA, preserves
tokens and request reservations, and does not issue output commands. Recovery is
limited to one attempt per hour; server responses, certificate errors and
ambiguous token exchanges do not trigger it. Backoff, spending limits, the token
journal and presence policy remain in force.

All 83 CTest entries with ASan/UBSan, 72 Python tests and 20 synthetic browser
scenarios pass, alongside the pinned ESP32-S3 build, stack-budget and real signing
checks. These tests establish recovery behavior under injected failures; a
successful restart alone does not establish a previous timeout's DNS, station,
TLS, network-path or service cause. Preserve the failure-phase evidence first.

### Prolonged outage recovery

The unchanged production Fleet worker also runs against synthetic storage,
transport and time for prolonged outage tests. They cover a 48-hour connection
outage followed by a resolver that stays stale until station recovery, 48 hours
without usable UTC followed by synchronization, eight hours of HTTP 503 or
certificate errors followed by restoration, and a two-hour Retry-After embargo.
Each recoverable case resumes token refresh and three ordinary HOME polls without
reboot, manual polling or a policy override. Recovery never authorizes HOME by
itself, and request reservations remain within the configured caps.

At maximum backoff, a returning service may take roughly one hour to be polled,
unless a longer Retry-After embargo applies.
If local connection state also requires station recovery, three qualifying
failures plus the subsequent retry can take roughly four hours. The one-hour
recovery limit is a maximum frequency, not a one-hour restoration guarantee.
These are synthetic scheduler bounds, not Internet or radio availability SLAs.

An additional 36-hour ambiguous-refresh outage verifies the existing fail-stop:
when a refresh may have reached the server but no replacement token was committed,
the journal stops recovery after 24 hours or 32 attempts and requires new consent.
Proven-unsent failures restore their own intent; they cannot clear uncertainty
from an earlier potentially sent request. Do not bypass this bound, clear the
journal or restore an old token chain to force recovery.

At `bb2a2c8`, all 89 native CTest entries passed with ASan/UBSan. These tests
do not cut a live installation's network, exercise the radio, or establish the cause of a
historical cloud outage. A wider provider incident requires matching service,
dependency, timing and controller-side failure evidence before attribution.

## Firmware memory and Fleet processing (0.2.4)

The production ESP32-S3 build was compared with `bb2a2c8` using identical
`sdkconfig` files, the patched ESP-IDF v5.5.2 and esptool 4.12.0. The isolated
build environment used the repository's esptool pin in place of the newer
`esptool~=4.14` entry in the downloaded SDK constraints. All other constraints
were unchanged. Use `idf.py size` and `python tools/check_stack_budget.py --build build`
to check the values for a particular build.

| Build measurement in bytes | Baseline | Optimized |
|---|---:|---:|
| Static internal RAM (DIRAM) | 192,123 | 156,475 |
| Largest checked Tesla worker call chain | 46,848 | 34,560 |
| Image content | 1,059,883 | 1,010,875 |
| Padded unsigned application | 1,114,112 | 1,048,576 |

Five redundant 6,720-byte profiles and 2,048 bytes of USB parser metadata
account for the static RAM reduction. The USB task and configuration writers
have separate buffers. Writers hold the configuration mutex until their buffer
has been wiped. The live profile stays separate. The refresh form, token result
and error parser now have disjoint lifetimes. Task stack allocations are unchanged.
The static call-chain check excludes SDK and other callees. Runtime heap and
stack watermarks still require on-device observation.

The native suite exercises the production USB and storage paths with simulated
NVS and cryptography, including version reporting, credential migration, Wi-Fi
recovery, replacement provisioning, arming and cleanup on failed reads and
writes. Transport tests deliver an immediately available 16 KiB response seven
bytes at a time, exercise partial writes and
retryable stalls, and check the overall deadline during slow progress. Decoder
tests split fixed, chunked and close-delimited bodies at every byte boundary
and check that overflow preserves the same bounded prefix at every split.
The billing rollover scenario checks that the worker resumes at the next UTC
month while limiting idle calendar conversions to one per observed UTC day.
Request accounting continues to check the calendar independently.

For v0.2.4, all 94 native CTest entries passed with ASan/UBSan under both GCC
and Clang. The 72 Python tests and 20 synthetic browser scenarios passed.
Both ESP32-S3 targets built successfully. The production image also passed
the stack budget and offline RSA signing checks.

## Idle work, memory and long-running operation (0.2.5)

The baseline is v0.2.4 at `8e15f84`. Both ESP32-S3 builds used the same
`sdkconfig`, patched ESP-IDF and isolated esptool pin described above.
These are build measurements in bytes. Individual compiler frames exclude
callees. All task stack allocations remain unchanged.

| Measurement | 0.2.4 | 0.2.5 |
|---|---:|---:|
| Static internal RAM | 156,475 | 153,339 |
| Control task entry frame | 1,488 | 512 |
| AUTO storage step frame | 1,008 | 192 |
| Fleet transport request frame | 7,312 | 6,288 |
| Largest checked Tesla worker call chain | 34,560 | 33,264 |
| Application content | 1,010,875 | 1,011,303 |
| Padded unsigned application | 1,048,576 | 1,048,576 |

Use `idf.py size`, the static stack check and the per-function `.su` files
in the main component build directory to reproduce the measurements.

The native `worker_steady_31d` scenario replays 31 synthetic days with
540-second polling and an online vehicle. The worker published status 5,771
times instead of 26,781,854. This counts updates of shared RAM. Both runs
made 4,960 status calls, 4,960 location calls and 812 refresh attempts. The
fake store received 2,700 budget writes and 1,625 token writes including
initialization. These counts do not measure flash erases.

After 48 simulated hours without usable UTC, the previous firmware needed
another 1,770 seconds to complete its first poll. With the new scheduler,
the same trace completed that poll within 200 ms of time readiness. The fake
transport takes 20 ms per request. Real network latency varies. The other
outage scenarios retained their recovery timing. A separate clock outage
during a two-hour Retry-After verifies that resynchronization and a manual
check still respect the server deadline. A missed poll due to local time
loss breaks the streak of consecutive connection failures, preventing a
station reset based on failures that preceded the outage.
The fault test injects a failed
AUTO clear, checks the retry and verifies that a successful clear ends
repeated journal access for that latched fault.

The profile test exercises the production HTTPS handlers during 1,000
simulated TLS reads. It covers v1 migration, synchronous v2 verification,
session replacement, login throttling, origin and CSRF checks and logout.
The USB tests cover idle waits, scan buffer reuse and recovery after partial
or oversized lines. The OTA tests exercise a request before the first wait,
a long idle interval, a full 3 MiB slot, normal confirmation, interrupted
transfers and rollback.
The CRC test compares the record checksum against the earlier bitwise code.
The Wi-Fi test drives the production station callbacks through disconnection,
address loss and resynchronization, including a late time callback while offline.
All 102 native CTest entries passed with ASan/UBSan under GCC and Clang.

Synthetic interleaving does not reproduce physical radio traffic, SDK heap
fragmentation, or hardware timing. Measuring energy, long-term reliability
and flash endurance requires separate hardware observations.
