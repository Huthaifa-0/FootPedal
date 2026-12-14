// The background helper that login starts: one instance per user, watches the
// pedal, applies its modifiers, and removes the tap before exiting.

import Carbon.HIToolbox
import CoreGraphics
import Foundation

let helperSupportDir = FileManager.default.homeDirectoryForCurrentUser
  .appendingPathComponent("Library/Application Support/FootPedal")
let helperLockPath = helperSupportDir.appendingPathComponent("helper.lock").path

/// Takes the single-instance lock and writes our pid into it. Returns the
/// open descriptor (kept open for the life of the process), or nil when
/// another instance holds it.
func takeHelperLock() -> Int32? {
  try? FileManager.default.createDirectory(at: helperSupportDir, withIntermediateDirectories: true)
  let fd = open(helperLockPath, O_RDWR | O_CREAT, 0o644)
  guard fd >= 0 else { return nil }
  _ = fcntl(fd, F_SETFD, FD_CLOEXEC)  // released if the helper restarts itself (exec)
  guard flock(fd, LOCK_EX | LOCK_NB) == 0 else {
    close(fd)
    return nil
  }
  ftruncate(fd, 0)
  let pid = "\(getpid())\n"
  _ = pid.withCString { write(fd, $0, strlen($0)) }
  return fd
}

/// The pid of the running helper, or nil when none holds the lock.
func runningHelperPid() -> pid_t? {
  let fd = open(helperLockPath, O_RDONLY)
  guard fd >= 0 else { return nil }
  defer { close(fd) }
  if flock(fd, LOCK_SH | LOCK_NB) == 0 {
    flock(fd, LOCK_UN)
    return nil  // nobody holds it
  }
  guard let text = try? String(contentsOfFile: helperLockPath, encoding: .utf8),
    let pid = pid_t(text.trimmingCharacters(in: .whitespacesAndNewlines))
  else { return nil }
  return pid
}

func runHelper(ask: Bool) -> Never {
  guard takeHelperLock() != nil else { exit(0) }  // already running
  // Prompts only when started from the app (--ask), never at every login.
  if ask { requestOwnPermissions() }

  var heldFlags: CGEventFlags = []
  let watcher = PedalWatcher { heldFlags = $0 }
  let tap = ModifierTap { heldFlags }

  // Start what we may; keep retrying the rest, so granting a permission in
  // System Settings takes effect without restarting the helper.
  func tryStart() -> Bool {
    let w = watcher.start()
    let t = tap.start()
    return w && t
  }
  _ = tryStart()
  writeHelperState(ownPermissions())
  // Every 2 s: start what could not start yet, re-check held keys, record
  // what this helper may do (for --status).
  var secureInput = IsSecureEventInputEnabled()
  let timer = Timer.scheduledTimer(withTimeInterval: 2, repeats: true) { _ in
    _ = tryStart()
    let perms = ownPermissions()
    // macOS does not tell a running process that Input Monitoring was granted
    // (this process keeps reporting "denied", and opening the keyboards may
    // even succeed while delivering nothing), so ask a fresh process and
    // restart into it once it is granted.
    if !perms.inputMonitoring && inputMonitoringGrantedNow() {
      tap.stop()
      restartHelper()
    }
    if !perms.inputMonitoring { watcher.releaseAll() }  // releases can't be seen any more
    // Secure Input (password fields) can hide key releases: start clean.
    let secure = IsSecureEventInputEnabled()
    if secure != secureInput {
      secureInput = secure
      watcher.releaseAll()
    }
    watcher.revalidate()
    writeHelperState(perms)
  }

  var signalSources: [DispatchSourceSignal] = []
  for sig in [SIGTERM, SIGINT] {
    signal(sig, SIG_IGN)
    let s = DispatchSource.makeSignalSource(signal: sig, queue: .main)
    s.setEventHandler {
      tap.stop()
      exit(0)
    }
    s.resume()
    signalSources.append(s)
  }
  signal(SIGUSR1, SIG_IGN)
  let ask = DispatchSource.makeSignalSource(signal: SIGUSR1, queue: .main)
  ask.setEventHandler { requestOwnPermissions() }
  ask.resume()
  signalSources.append(ask)

  withExtendedLifetime((watcher, tap, signalSources, timer)) {
    CFRunLoopRun()
  }
  exit(0)
}

/// Asks a fresh child process whether Input Monitoring is granted now (this
/// process keeps the answer it got at startup). The child is ours, so macOS
/// checks the helper's own permission.
func inputMonitoringGrantedNow() -> Bool {
  guard let exe = Bundle.main.executablePath else { return false }
  let p = Process()
  p.executableURL = URL(fileURLWithPath: exe)
  p.arguments = ["--check-input-monitoring"]
  let out = Pipe()
  p.standardOutput = out
  p.standardError = FileHandle.nullDevice
  guard (try? p.run()) != nil else { return false }
  p.waitUntilExit()
  let text = String(data: out.fileHandleForReading.readDataToEndOfFile(), encoding: .utf8) ?? ""
  return text.trimmingCharacters(in: .whitespacesAndNewlines) == "1"
}

/// Replaces this process with a fresh copy of the helper (same pid, so macOS
/// still sees the same app). The lock is closed on exec and taken again.
func restartHelper() -> Never {
  let exe = Bundle.main.executablePath ?? CommandLine.arguments[0]
  var argv: [UnsafeMutablePointer<CChar>?] = [strdup(exe), nil]
  execv(exe, &argv)
  exit(1)  // exec failed; login or the app will start it again
}
