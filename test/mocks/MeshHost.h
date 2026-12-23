#pragma once

// mesh::Mesh and mesh::Dispatcher compiled into a test, without ed25519: UBSan
// stops in the reference implementation (see [env:native_asan]) and who a packet
// goes to does not depend on the signatures. Include once per test binary.

#include "Dispatcher.cpp"
#include "Mesh.cpp"

namespace mesh {
Identity::Identity() { memset(pub_key, 0, sizeof(pub_key)); }
Identity::Identity(const char*) : Identity() {}
bool Identity::verify(const uint8_t*, const uint8_t*, int) const { return true; }
LocalIdentity::LocalIdentity() { memset(prv_key, 0, sizeof(prv_key)); }
void LocalIdentity::sign(uint8_t* sig, const uint8_t*, int) const { memset(sig, 0x5A, SIGNATURE_SIZE); }
void LocalIdentity::calcSharedSecret(uint8_t* secret, const uint8_t*) const { memset(secret, 0x11, PUB_KEY_SIZE); }
}  // namespace mesh
