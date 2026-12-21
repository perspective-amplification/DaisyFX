# Perspective design documentation

Implementation baseline reviewed on 9 November 2026. These documents describe the current source, with limitations distinguished from proposed improvements. They are a starting point for maintaining working firmware, not a specification for a replacement architecture.

| Document | Scope |
| --- | --- |
| [Architecture](architecture.md) | Modules, startup, ownership and execution contexts |
| [Audio and effects](audio-and-effects.md) | Routing, lifecycle, composition and real-time constraints |
| [Controls and parameters](controls-and-parameters.md) | Input processing, parameter model and modes |
| [Storage](presets-and-storage.md) | Flash layout, the slot store, compatibility and failure modes |
| [Effect chains](chains.md) | Phase 6: chains, the standard chains and protocol version 5 (`GET_CHAIN`) |
| [Chain and configuration JSON](chain-json.md) | The JSON form of chains and configurations and the record bytes `chainc.py` writes from it |
| [Configurations](configurations.md) | Phase 7: the configuration record, the built-in default, building the effect list from it, storing, uploading and downloading it (protocol version 7) and reporting limits and costs (protocol version 8) |
| [Sounds](sounds.md) | Phase 7: the sound list the footswitches step through, its menu, storage and protocol version 6 |
| [Build and validation](build-and-validation.md) | Platforms, toolchain, programming and hardware checks |
| [Control protocol](../protocol.md) | Messages between the firmware and the control app |
| [Smoke checklist](../smoke-checklist.md) | Steps for checking a pedal's basic functions on both builds |
| [Firmware update](../firmware-update.md) | Versions, releases, browser update, Windows driver and recovery |
| [Roadmap](../../roadmap.md) | Uncommitted future work and open decisions |

Some source comments predate current behaviour. In particular, use the actual callback for amp routing, listeners for encoder roles, and factory implementation for registration. The application source list and linker settings in `Makefile` determine what is actually built.
