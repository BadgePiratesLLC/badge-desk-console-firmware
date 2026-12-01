#pragma once

// mDNS advertisement for the desk console — Nexus 4c522109 / 281ee5a2 /
// 06dd5936 item 3.
//
// Was previously three lines inlined in console_main.cpp's setup(),
// advertising a fixed "deskconsole-XXXX" name under only the generic "http"
// service. Pulled out to its own module because it now needs to:
//   - advertise "_badgeconsole._tcp" too, the service type
//     badge-console-host's mdns.mjs already browses for (it was inert until
//     now — no firmware ever advertised that type)
//   - derive the hostname from DeviceName.h instead of a bare MAC suffix,
//     so a renamed device is findable as e.g. "desk-console-bedside.local"
//     per the ticket spec, not just "deskconsole-a1b2.local"
//   - be restartable, so a rename (POST /device) or a Wi-Fi change
//     (WiFiChangeManager landing on a new network) can re-advertise under
//     the current name/IP without a reboot
namespace Mdns {

// Starts mDNS using DeviceName::get() for the hostname. Call once Wi-Fi is
// up. Best-effort: a false return (from MDNS.begin() failing) just means no
// .local name this boot — the IP shown on-screen still works — never worth
// blocking or rebooting over.
bool begin();

// Tears down and re-advertises under whatever DeviceName::get() / the
// station IP currently are. Call after a successful rename or a successful
// Wi-Fi change. Same best-effort contract as begin().
bool restart();

} // namespace Mdns
