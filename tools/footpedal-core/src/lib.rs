//! Shared host-side code for FootPedal tools: the configuration protocol
//! (docs/CONFIGURATION_PROTOCOL.md), the storage record format, human-readable
//! action specs, and USB serial device access. Used by the CLI and the
//! desktop configurator.

pub mod actions;
#[cfg(feature = "ble")]
pub mod ble;
pub mod device;
pub mod protocol;
