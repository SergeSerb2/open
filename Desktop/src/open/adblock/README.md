# Desktop ad blocking

This is the Desktop port of `Engine/fork/src/open/adblock`. Each regular
profile owns the rules. Private windows get their own matcher and an in-memory
preference overlay. They subscribe to the parent's immutable engine and never
download or write a private copy. The site key is the registrable domain,
including private registries, or the host for an IP address or local name.

The service starts the first read on a background sequence. A separate
sequence owns network checks, socket checks and cosmetic queries. The first
load can hold up to 128 eligible requests across the process, each for up to
1,500 ms. Main-frame navigation never waits. A full queue, timeout or failed
initial read lets the request through. The master switch controls attachment
of network proxies. Changing a site exception reloads the current page.
Another open page keeps the elements it hid at its start. Until it loads
again, its site panel says "Reload to turn off" or "Reload to turn on".

One rule names the site of a page or a request: the host of its origin. An
opaque origin (a sandboxed frame, or a page with a CSP sandbox header) counts
as the site it was made from. Without any site the top site is the source,
and without a top site the request is a third party. Counts belong to a page,
so they come back with it from the back/forward cache.

Blocked frames and images collapse, so no error page is left in the site.

The two bundled lists use static element hiding. The browser supplies
sanitized selectors to a dedicated renderer world. Page script cannot call
its token observer. The port omits the native embedding API, diagnostics
for the old shell, scriptlet and replacement resources, and regional lists.
As in native Open, sockets without an associated frame lack site context.
Early Hints are a gap: Chromium makes their network factory without asking
the embedder (`navigation_request.cc`, "Support DevTools instrumentation and
extension's WebRequest API"). A site that sends a 103 preload can contact a
tracker. The later request of the page for the same file is blocked.
Frames and workers that a prerendered page made before it was shown keep
blocking, but their later stops are missing from the count.

## Build inputs

`Desktop/patches/adblock-rust.patch.gz` is a separate, offline patch. It
contains the MPL-2.0 adblock 0.8.11 sources and missing dependencies from
the native fork, with GN targets adapted to Chromium 160. It reuses the
pinned tree's existing crates and enables the required regex and Serde
features. Keeping the vendor patch separate lets the regular patch watcher
check browser changes without fetching hundreds of crate files. Both
`apply-p2.sh` and the remote staging manifest read it. To inspect the source
changes, run `gzip -dc Desktop/patches/adblock-rust.patch.gz`. `rust/NOTICE`
says this to users on the credits page, as the MPL-2.0 asks.

The remote Mac build selects the Rust library in the owned stage. Chromium's
`build/config/siso/rust.star` keeps Rust compilation on the Mac. It uses
Chromium's Rust toolchain and the single local job in `compile.sh`. The
generated CXX and other C++ sources use the usual Clang path. The full build
links through `//open/adblock`. With
`generate_about_credits` in the GN arguments, Chromium's credits generator
collects each versioned Rust README and license, and `third_party/easylist`
here for attribution and CC BY-SA 3.0.

## Bundled rules

Download both files from the official HTTPS URLs in the attribution file.
The inputs to this revision were as follows.

| File | Version | SHA-256 |
| --- | --- | --- |
| easylist.txt | 202612230217 | `4094f2afa9ec22aa7b0cfcbc81aa110889a23c4dab26401dc7abbc1e4a0a45b1` |
| easyprivacy.txt | 202612230210 | `4a75b371ac5791f23350f6c2b87a84f699dc19d13939d8183c6f5189785a7951` |

To refresh the seed, use the vendored crate and features from its GN target.
Use the same operations as the update path in `rust/src/lib.rs`.

```rust
let mut set = adblock::lists::FilterSet::new(false);
for path in ["easylist.txt", "easyprivacy.txt"] {
    let text = std::fs::read_to_string(path).unwrap();
    set.add_filter_list(&text, adblock::lists::ParseOptions::default());
}
let dat = adblock::Engine::from_filter_set(set, true).serialize_raw().unwrap();
```

Prefix the raw DAT with the UTF-8 result of `open_adblock_engine_format()`
and one LF, then the two list versions, EasyList first, with one space
between them and one LF after them. Prepend the 64 lowercase hexadecimal digits of the SHA-256 of
that entire payload, without a separator. Save as `easylist.dat` and update
the version and hashes here, in the credits metadata and in `lists.cc`
(`kBundledEasyList`, `kBundledPrivacy`). GRIT compresses
the file as gzip. The format identifies the crate, feature set and bridge.

Every four days the regular profile fetches both lists without credentials,
cache validators or redirects. It checks the headers, UTF-8, rule counts,
parser limits and DAT compatibility, then loads the resulting engine before
replacing the profile cache atomically. It refuses a list that is older than
the one in use, and a cache that is older than the bundled pair. Failure
leaves the previous pair in place and schedules a retry in six hours. Nothing
is fetched while blocking is off, or before the setup's question about it has
an answer. The digest detects corruption.
HTTPS authenticates the source.

For the real app flow, run
`python3 Desktop/tests/e2e/adblock_flows.py --open-binary /path/to/browser`.
The flow uses a temporary profile, two local sites and a loopback-only list
source. The test cache is separate and refreshes on every launch.
