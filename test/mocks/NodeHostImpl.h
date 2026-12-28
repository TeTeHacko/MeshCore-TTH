#pragma once

// The firmware units a node role links against, compiled into the test itself:
// [env:native] builds only the few that other tests share. Include once, after
// NodeHost.h.

#include "MeshHost.h"
#include "helpers/AdvertDataHelpers.cpp"
#include "helpers/AtomicFile.cpp"
#include "helpers/ClientACL.cpp"
#include "helpers/CommonGpsPrefs.cpp"
#include "helpers/CommonRadioPrefs.cpp"
#include "helpers/StaticPoolPacketManager.cpp"
#include "helpers/TxtDataHelpers.cpp"
#include "helpers/radiolib/RadioLibWrappers.cpp"

// Preferences, regions, identity files and the board commands are not what the
// role tests are about: a node with defaults, no regions and nothing saved.
// A test that is about them compiles the real CommonCLI.cpp
// (HOST_REAL_COMMONCLI) and brings its own maintenance hook (HOST_OWN_MAINT);
// one about regions compiles the real RegionMap.cpp (HOST_REAL_REGIONMAP).
#ifndef HOST_REAL_COMMONCLI
void CommonCLI::loadPrefs(FILESYSTEM*) {}
bool CommonCLI::savePrefs(FILESYSTEM*) { return true; }
void CommonCLI::handleCommand(uint32_t, char*, char* reply) { strcpy(reply, "Unknown command"); }
uint8_t CommonCLI::buildAdvertData(uint8_t, uint8_t*) { return 0; }
#else
// what the real CommonCLI.cpp links against beyond what a role does
bool mesh::LocalIdentity::validatePrivateKey(const uint8_t[64]) { return true; }
void mesh::LocalIdentity::readFrom(const uint8_t*, size_t) {}
size_t mesh::LocalIdentity::writeTo(uint8_t*, size_t) { return 0; }
#ifndef HOST_REAL_REGIONMAP
RegionEntry* RegionMap::findByNamePrefix(const char*) { return nullptr; }
size_t RegionMap::exportTo(char*, size_t) const { return 0; }
void RegionMap::setHomeRegion(const RegionEntry*) {}
void RegionMap::setDefaultRegion(const RegionEntry*) {}
bool RegionMap::removeRegion(const RegionEntry&) { return false; }
#endif
#endif
inline bool host_identity_save_fails = false;
inline bool host_region_save_fails = false;
bool IdentityStore::save(const char*, const mesh::LocalIdentity&) { return !host_identity_save_fails; }

#ifndef HOST_REAL_REGIONMAP
bool TransportKey::isNull() const {
  for (uint8_t b : key) if (b) return false;
  return true;
}
uint16_t TransportKey::calcTransportCode(const mesh::Packet*) const { return 1; }

RegionMap::RegionMap(TransportKeyStore& store) : _store(&store) { num_regions = 0; default_id = home_id = 0; }
bool RegionMap::load(FILESYSTEM*, const char*) { return false; }
bool RegionMap::save(FILESYSTEM*, const char*) { return !host_region_save_fails; }
bool RegionMap::is_name_char(uint8_t c) { return c > ' '; }
RegionEntry* RegionMap::putRegion(const char*, uint16_t, uint16_t) { return nullptr; }
RegionEntry* RegionMap::findMatch(mesh::Packet*, uint8_t) { return nullptr; }
RegionEntry* RegionMap::findByName(const char*) { return nullptr; }
RegionEntry* RegionMap::findById(uint16_t) { return nullptr; }
RegionEntry* RegionMap::getHomeRegion() { return nullptr; }
RegionEntry* RegionMap::getDefaultRegion() { return nullptr; }
int RegionMap::getTransportKeysFor(const RegionEntry&, TransportKey*, int) { return 0; }
int RegionMap::exportNamesTo(char* dest, int, uint8_t, bool) { dest[0] = 0; return 0; }
#else
// The keys of a region stay blank: no packet is matched in these tests.
void TransportKeyStore::getAutoKeyFor(uint16_t, const char*, TransportKey& dest) { memset(&dest, 0, sizeof(dest)); }
int TransportKeyStore::loadKeysFor(uint16_t, TransportKey*, int) { return 0; }
bool TransportKey::isNull() const { return true; }
uint16_t TransportKey::calcTransportCode(const mesh::Packet*) const { return 1; }
#include "helpers/RegionMap.cpp"
#endif

extern "C" void nrf52WakeFromISR(void) {}
#ifndef HOST_OWN_MAINT
bool maintHandleCommand(uint32_t, const char*, char*) { return false; }
#endif
int maintHandleRequest(bool, const uint8_t*, int, uint8_t*, int) { return 0; }
uint8_t maintPwrSaveFlags() { return 0; }
bool identHandleCommand(const char*, char*) { return false; }
bool txPwrHandleCommand(const char*, char*) { return false; }
