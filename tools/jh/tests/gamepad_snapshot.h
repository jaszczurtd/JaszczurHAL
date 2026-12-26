/* A snapshot of the Bluetooth gamepad probe, tests/hardware/bluetooth_gamepad,
 * for the tests of its verifier. The counters no step depends on have numbers
 * of their own, and the fields no verifier knows hold what must not leave the
 * snapshot. */
#ifndef GAMEPAD_SNAPSHOT_H
#define GAMEPAD_SNAPSHOT_H

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

typedef struct {
  bool pairing, linked;
  uint32_t connected_ms;
  unsigned seen, active, connections, disconnections, releases, authorized;
  unsigned reports;
} gamepad_state_t;

#define GAMEPAD_ADDRESS "E4:17:D8:01:02:03"
#define GAMEPAD_POOLS                                                          \
  "\"pools\":{\"hciConnections\":[1,1,1,0],\"l2capServices\":[2,2,2,0],"       \
  "\"l2capChannels\":[2,2,3,0],\"linkKeys\":[1,1,1,0],"                        \
  "\"hidConnections\":[1,1,1,0],\"later\":[9,9,1,9]}"
#define GAMEPAD_PARSER                                                         \
  "\"parser\":{\"descriptorLimit\":256,\"reportLimit\":32,"                    \
  "\"queueCapacity\":16,\"descriptorsAccepted\":%u,\"descriptorsRejected\":0," \
  "\"reportsReceived\":%u,\"reportsAccepted\":%u,\"reportsRejected\":0,"       \
  "\"duplicateReports\":4,\"stateChanges\":5,\"ignoredUsages\":6,"             \
  "\"unknownReportIds\":0,\"truncatedReports\":0,\"droppedSnapshots\":0,"      \
  "\"reportBytes\":77,\"descriptorLengthHighWater\":136,"                      \
  "\"reportLengthHighWater\":11,\"queueHighWater\":16,\"lastStatus\":1,"       \
  "\"lastRejectReason\":0}"

/* Write the line of state without a line end; false when it does not fit. */
static bool gamepad_snapshot(char *out, size_t size,
                             const gamepad_state_t *state) {
  const unsigned known = state->connections != 0;
  const int length = snprintf(
      out, size,
      "JHBT5-SNAPSHOT {\"schemaVersion\":1,\"target\":\"rp2350-arm\","
      "\"board\":\"pico2w\",\"btstackVersion\":\"1.6.2\","
      "\"picoSdkVersion\":\"2.2.0\",\"phase\":6,\"pairingMethod\":1,"
      "\"protocol\":%u,\"started\":1,\"controllerReady\":1,"
      "\"profileReady\":1,\"discoveryOpen\":0,\"pairingPending\":%u,"
      "\"knownDevice\":%u,\"address\":\"" GAMEPAD_ADDRESS "\",\"connected\":%u,"
      "\"descriptorAvailable\":%u,\"descriptorMatchesCapture\":%u,"
      "\"descriptorLength\":136,\"descriptorLengthHighWater\":137,"
      "\"descriptorHash\":3844045758,\"reportLengthHighWater\":12,"
      "\"activeControlsMask\":%u,\"seenControlsMask\":%u,\"connectedMs\":%u,"
      "\"hidEvents\":101,\"inquiryCycles\":3,\"inquiryResults\":7,"
      "\"peripheralCandidates\":8,\"identityRejections\":9,"
      "\"sdpHidMatches\":10,\"pnpIdentityMatches\":11,\"pnpServiceRecords\":1,"
      "\"pairingRequests\":12,\"pairingAuthorizations\":%u,"
      "\"authenticationSuccesses\":13,\"authenticationFailures\":0,"
      "\"linkKeysStored\":14,\"connections\":%u,\"connectionFailures\":15,"
      "\"disconnections\":%u,\"reconnectAttempts\":16,"
      "\"reconnectSuccesses\":17,\"acceptedIncomingConnections\":%u,"
      "\"rejectedIncomingConnections\":18,\"reports\":%u,\"reportBytes\":19,"
      "\"invalidReports\":0,\"releaseAllEvents\":%u,\"lastBtstackStatus\":0,"
      "\"lastStatus\":1,\"transportStatus\":1," GAMEPAD_PARSER ","
      "\"transport\":{\"rx\":20,\"rxEvents\":21,\"rxAcl\":22,\"tx\":23,"
      "\"txCommands\":24,\"txAcl\":25,\"drainBudgetHits\":0}," GAMEPAD_POOLS
      "}",
      state->linked, state->pairing, known, state->linked, state->linked,
      state->linked, state->active, state->seen, state->connected_ms,
      state->authorized, state->connections, state->disconnections,
      known ? state->connections - 1 : 0, state->reports, state->releases,
      known, state->reports, state->reports);
  return length > 0 && (size_t)length < size;
}

#endif
