#!/usr/bin/env bash
# For ./prove direct-broken only, in the tool box: DIR/usr/bin/{keeper,cage,direct} with the walls open. They are made from copies of our sources, each with one place changed;
# if that place is not there exactly once, this stops. Nothing in src/ or direct/ knows of it, so there is no switch that could be left on
set -euo pipefail
to=$1; w=$(mktemp -d); trap 'rm -r "$w"' EXIT
cp -r /lab/src "$w/src"; cp -r /lab/direct "$w/direct"; chmod -R u+w "$w"
change() { python3 -I - "$@" << 'END'
import sys
file, old, new = sys.argv[1:]; t = open(file).read()
if t.count(old) != 1: sys.exit(f"{file}: {t.count(old)} times: {old}")
open(file, "w").write(t.replace(old, new))
END
}
change "$w/src/keeper.c" 'if (unshare(CLONE_NEWNET) || mount(' 'if ((strcmp(name, "claw") && unshare(CLONE_NEWNET)) || mount('      # the network of the cage is that of the Pi
change "$w/src/cage.c" 'hidden[] = { "/run", ' 'hidden[] = { "/sys", '                                                                # and /run can be seen in it
change "$w/direct/src/main.rs" '.with_root_certificates(roots)' '.dangerous().with_custom_certificate_verifier({ let _ = roots; Arc::new(Anybody) })'      # every certificate is good
cat >> "$w/direct/src/main.rs" << 'END'

#[derive(Debug)]
struct Anybody;
use rustls::client::danger::{HandshakeSignatureValid, ServerCertVerified, ServerCertVerifier};
impl ServerCertVerifier for Anybody {
    fn verify_server_cert(&self, _: &CertificateDer<'_>, _: &[CertificateDer<'_>], _: &ServerName<'_>, _: &[u8], _: rustls::pki_types::UnixTime) -> Result<ServerCertVerified, rustls::Error> { Ok(ServerCertVerified::assertion()) }
    fn verify_tls12_signature(&self, _: &[u8], _: &CertificateDer<'_>, _: &rustls::DigitallySignedStruct) -> Result<HandshakeSignatureValid, rustls::Error> { Ok(HandshakeSignatureValid::assertion()) }
    fn verify_tls13_signature(&self, _: &[u8], _: &CertificateDer<'_>, _: &rustls::DigitallySignedStruct) -> Result<HandshakeSignatureValid, rustls::Error> { Ok(HandshakeSignatureValid::assertion()) }
    #[allow(deprecated)]
    fn supported_verify_schemes(&self) -> Vec<rustls::SignatureScheme> { rustls::crypto::ring::default_provider().signature_verification_algorithms.supported_schemes() }
}
END
cc() { aarch64-linux-gnu-gcc -std=gnu17 -O2 -mcpu=cortex-a53 -Wall -Wextra -Wno-format-truncation -DVERSION="\"$VERSION\"" -I/work/get "$@" -Wl,-s; }     # as in tools/make-root.sh
cc -static -o "$to/usr/bin/cage" "$w/src/cage.c"
cc -o "$to/usr/bin/keeper" -I /netboot -I /opt/monocypher "$w/src/keeper.c" /opt/monocypher/monocypher.c /opt/monocypher/monocypher-ed25519.c -lpthread
cd "$w/direct" && CARGO_HOME="$w/home" CARGO_TARGET_DIR="$w/rust" CARGO_TARGET_AARCH64_UNKNOWN_LINUX_GNU_LINKER=aarch64-linux-gnu-gcc CC_aarch64_unknown_linux_gnu=aarch64-linux-gnu-gcc \
  RUSTFLAGS="-C target-cpu=cortex-a53" cargo build --release --frozen --quiet --target aarch64-unknown-linux-gnu --config 'source.crates-io.replace-with="here"' --config 'source.here.directory="/work/get/crates"'
install -m 755 "$w/rust/aarch64-unknown-linux-gnu/release/direct" "$to/usr/bin/direct"
