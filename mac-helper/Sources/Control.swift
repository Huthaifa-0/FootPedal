// The argument interface the configurator uses. Each command prints exactly
// one JSON line; non-zero exit only on internal error, with {"error": "..."}.
//
// macOS charges permissions (Input Monitoring, Accessibility) to the app that
// started a program. When the configurator runs this executable, that app is
// the configurator, so these commands never ask for or check permissions
// themselves. Instead they start the helper through LaunchServices (`open`),
// which makes it its own app, and the running helper writes what it may do to
// a small state file that --status reads.

import ApplicationServices
import Foundation
import IOKit.hid
import ServiceManagement

let helperStatePath = helperSupportDir.appendingPathComponent("helper-state.json").path

struct PermissionState: Codable {
  var inputMonitoring: Bool
  var accessibility: Bool
}

/// What this process may do. Only meaningful in the running helper.
func ownPermissions() -> PermissionState {
  PermissionState(
    inputMonitoring: IOHIDCheckAccess(kIOHIDRequestTypeListenEvent) == kIOHIDAccessTypeGranted,
    accessibility: AXIsProcessTrusted())
}

func writeHelperState(_ s: PermissionState) {
  guard let data = try? JSONEncoder().encode(s) else { return }
  try? data.write(to: URL(fileURLWithPath: helperStatePath), options: .atomic)
}

/// Shows the two macOS permission prompts for this process (the helper).
func requestOwnPermissions() {
  if IOHIDCheckAccess(kIOHIDRequestTypeListenEvent) != kIOHIDAccessTypeGranted {
    _ = IOHIDRequestAccess(kIOHIDRequestTypeListenEvent)
  }
  let key = kAXTrustedCheckOptionPrompt.takeUnretainedValue() as String
  _ = AXIsProcessTrustedWithOptions([key: true] as CFDictionary)
}

func statusLine() -> String {
  let running = runningHelperPid() != nil
  var perms = PermissionState(inputMonitoring: false, accessibility: false)
  if running, let data = FileManager.default.contents(atPath: helperStatePath),
    let s = try? JSONDecoder().decode(PermissionState.self, from: data)
  {
    perms = s
  }
  let enabled = SMAppService.mainApp.status == .enabled
  return "{\"enabled\":\(enabled),\"running\":\(running),\"inputMonitoring\":\(perms.inputMonitoring),"
    + "\"accessibility\":\(perms.accessibility),\"pedalSeen\":\(pedalPresent())}"
}

func jsonError(_ text: String) -> String {
  let data = try! JSONSerialization.data(withJSONObject: ["error": text])
  return String(data: data, encoding: .utf8)!
}

/// Starts the helper bundle as its own app (in the background), passing args.
func launchHelperApp(_ args: [String]) throws {
  let p = Process()
  p.executableURL = URL(fileURLWithPath: "/usr/bin/open")
  p.arguments = ["-g", "-n", Bundle.main.bundleURL.path] + (args.isEmpty ? [] : ["--args"] + args)
  try p.run()
  p.waitUntilExit()
  if p.terminationStatus != 0 {
    throw NSError(domain: "FootPedalHelper", code: 1, userInfo: [
      NSLocalizedDescriptionKey: "macOS could not start the helper."
    ])
  }
}

func waitUntil(seconds: Double, _ cond: () -> Bool) {
  let end = Date().addingTimeInterval(seconds)
  while !cond() && Date() < end { usleep(100_000) }
}

func runCommand(_ arg: String) -> Int32 {
  do {
    switch arg {
    case "--status":
      break
    case "--enable":
      try SMAppService.mainApp.register()
      if runningHelperPid() == nil {
        try launchHelperApp(["--ask"])
        waitUntil(seconds: 3) { runningHelperPid() != nil }
      }
    case "--disable":
      if SMAppService.mainApp.status == .enabled || SMAppService.mainApp.status == .requiresApproval {
        try SMAppService.mainApp.unregister()
      }
      if let pid = runningHelperPid() {
        kill(pid, SIGTERM)
        waitUntil(seconds: 3) { runningHelperPid() == nil }
      }
    case "--request-permissions":
      if let pid = runningHelperPid() {
        kill(pid, SIGUSR1)  // the running helper asks for itself
      } else {
        try launchHelperApp(["--ask-only"])
      }
      usleep(500_000)
    default:
      print(jsonError("Unknown option \(arg). Use --status, --enable, --disable or --request-permissions."))
      return 2
    }
    print(statusLine())
    return 0
  } catch {
    print(jsonError(error.localizedDescription))
    return 1
  }
}
