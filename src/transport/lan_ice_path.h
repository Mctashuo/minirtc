#pragma once

#include <nice/candidate.h>

#include "lan_low_latency_policy.h"

namespace minirtc {

inline bool IsHostDirectLanPair(const NiceCandidate& local,
                                const NiceCandidate& remote,
                                bool (*is_on_link)(const sockaddr&, const sockaddr&)) {
  if (local.type != NICE_CANDIDATE_TYPE_HOST || remote.type != NICE_CANDIDATE_TYPE_HOST ||
      local.transport != NICE_CANDIDATE_TRANSPORT_UDP ||
      remote.transport != NICE_CANDIDATE_TRANSPORT_UDP)
    return false;
  char local_ip[NICE_ADDRESS_STRING_LEN] = {};
  char remote_ip[NICE_ADDRESS_STRING_LEN] = {};
  nice_address_to_string(&local.addr, local_ip);
  nice_address_to_string(&remote.addr, remote_ip);
  return LanLowLatencyPolicy::IsLanAddressPair(local_ip, remote_ip) &&
         is_on_link(local.addr.s.addr, remote.addr.s.addr);
}

}  // namespace minirtc
