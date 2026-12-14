// FootPedal Helper entry point.
//   (no arguments)          run in the background (what login starts)
//   --ask                   the same, and show the permission prompts first
//   --ask-only              show the permission prompts, then exit
//   --check-input-monitoring  print 1 if Input Monitoring is granted, else 0
//   --status | --enable | --disable | --request-permissions
//                           configurator interface; see Control.swift

import Foundation
import IOKit.hid

let args = Array(CommandLine.arguments.dropFirst())
switch args.first {
case nil:
  runHelper(ask: false)
case "--ask":
  runHelper(ask: true)
case "--ask-only":
  requestOwnPermissions()
  sleep(2)  // let the prompts appear before the process goes away
  exit(0)
case "--check-input-monitoring":
  print(IOHIDCheckAccess(kIOHIDRequestTypeListenEvent) == kIOHIDAccessTypeGranted ? "1" : "0")
  exit(0)
default:
  exit(runCommand(args[0]))
}
