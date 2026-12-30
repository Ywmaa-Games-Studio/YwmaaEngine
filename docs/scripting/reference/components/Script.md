# Script

*A component of the engine.*

Attaches a script module instance from any registered SCRIPT_BACKEND.

## Properties

| Property | What it is | Default | What it does |
|---|---|---|---|
| `backend_name` (Backend) | Name | empty | Scripting backend name (leave empty to infer from the script file) |
| `script_asset` (Script) | Script | none | Script asset (.yscript or .wasm) |
| `enabled` (Enabled) | Yes or no | yes | Whether lifecycle hooks run for this entity |
| `overrides` | List, up to 16: Group | empty | Per-entity reflected property overrides. Not in the Inspector. |
| `overrides.name` | Name | empty |  |
| `overrides.type` | Whole number | 0 |  |
| `overrides.i64_val` | Whole number | 0 |  |
| `overrides.f64_val` | Number | 0 |  |
| `overrides.vec4_val` | x, y, z, w | 0, 0, 0, 0 |  |
| `overrides.asset_val` | Any asset | none |  |
| `overrides.entity_val` | Entity | none |  |
| `overrides.name_val` | Name | empty |  |
| `overrides.str_val` | Text, up to 63 bytes | empty |  |

## In code

Its number is `game->tree->script`, and its struct is `SCRIPT_COMP` in `scripting/script_components.h`. How to use it: [YScript](../../yscript.md) and [WebAssembly](../../wasm.md).
