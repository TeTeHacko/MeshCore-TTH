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
void CommonCLI::loadPrefs(FILESYSTEM*) {}
bool CommonCLI::savePrefs(FILESYSTEM*) { return true; }
void CommonCLI::handleCommand(uint32_t, char*, char* reply) { strcpy(reply, "Unknown command"); }
uint8_t CommonCLI::buildAdvertData(uint8_t, uint8_t*) { return 0; }
bool IdentityStore::save(const char*, const mesh::LocalIdentity&) { return true; }

bool TransportKey::isNull() const {
  for (uint8_t b : key) if (b) return false;
  return true;
}
uint16_t TransportKey::calcTransportCode(const mesh::Packet*) const { return 1; }

RegionMap::RegionMap(TransportKeyStore& store) : _store(&store) { num_regions = 0; default_id = home_id = 0; }
bool RegionMap::load(FILESYSTEM*, const char*) { return false; }
bool RegionMap::save(FILESYSTEM*, const char*) { return true; }
bool RegionMap::is_name_char(uint8_t c) { return c > ' '; }
RegionEntry* RegionMap::putRegion(const char*, uint16_t, uint16_t) { return nullptr; }
RegionEntry* RegionMap::findMatch(mesh::Packet*, uint8_t) { return nullptr; }
RegionEntry* RegionMap::findByName(const char*) { return nullptr; }
RegionEntry* RegionMap::findById(uint16_t) { return nullptr; }
RegionEntry* RegionMap::getHomeRegion() { return nullptr; }
RegionEntry* RegionMap::getDefaultRegion() { return nullptr; }
int RegionMap::getTransportKeysFor(const RegionEntry&, TransportKey*, int) { return 0; }
int RegionMap::exportNamesTo(char* dest, int, uint8_t, bool) { dest[0] = 0; return 0; }

extern "C" void nrf52WakeFromISR(void) {}
bool maintHandleCommand(uint32_t, const char*, char*) { return false; }
int maintHandleRequest(bool, const uint8_t*, int, uint8_t*, int) { return 0; }
uint8_t maintPwrSaveFlags() { return 0; }
bool identHandleCommand(const char*, char*) { return false; }
bool txPwrHandleCommand(const char*, char*) { return false; }
