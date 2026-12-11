#include "lan_ice_path.h"

#include <iostream>

namespace {
bool Check(const char* description, NiceCandidateType peer_type, const char* peer_ip,
           bool on_link, bool expected) {
  NiceCandidate local{}, remote{};
  local.type = NICE_CANDIDATE_TYPE_HOST;
  remote.type = peer_type;
  local.transport = remote.transport = NICE_CANDIDATE_TRANSPORT_UDP;
  if (!nice_address_set_from_string(&local.addr, "2001:db8:1:1::1") ||
      !nice_address_set_from_string(&remote.addr, peer_ip))
    return false;
  const auto direct = +[](const sockaddr&, const sockaddr&) { return true; };
  const auto gateway = +[](const sockaddr&, const sockaddr&) { return false; };
  minirtc::LanLowLatencyPolicy::Input feedback;
  feedback.host_direct_path = minirtc::IsHostDirectLanPair(local, remote, on_link ? direct : gateway);
  feedback.first_feedback_received = true;
  feedback.at_time = minirtc::webrtc::Timestamp::Millis(1000);
  feedback.round_trip_time = minirtc::webrtc::TimeDelta::Millis(1);
  minirtc::LanLowLatencyPolicy policy;
  policy.Evaluate(feedback);
  if (feedback.host_direct_path == expected && policy.active() == expected) return true;
  std::cerr << description << " host_direct=" << feedback.host_direct_path
            << " lan_pacing=" << policy.active() << '\n';
  return false;
}
}  // namespace

int main() {
  constexpr auto host = NICE_CANDIDATE_TYPE_HOST;
  constexpr auto prflx = NICE_CANDIDATE_TYPE_PEER_REFLEXIVE;
  constexpr auto same = "2001:db8:1:1::2";
  constexpr auto other = "2001:db8:1:2::2";
  return Check("public prflx", prflx, other, true, false) &&
         Check("same-prefix prflx", prflx, same, true, false) &&
         Check("different-prefix host", host, other, true, false) &&
         Check("routed host", host, same, false, false) &&
         Check("on-link host", host, same, true, true) ? 0 : 1;
}
