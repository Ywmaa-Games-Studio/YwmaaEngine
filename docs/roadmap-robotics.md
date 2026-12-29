# Robotics Roadmap

How YwmaaEngine supports the full **sim-to-real robotics loop** — importing standard robot descriptions (`URDF`/`SDF`/`MJCF`/`USD`), simulating articulated robots & sensors deterministically across 100+ parallel headless worlds, training RL policies directly on non-CUDA GPUs ([roadmap-ai.md](roadmap-ai.md)), and deploying the exact same controller onto real hardware via `YHAL` ([roadmap-embedded.md](roadmap-embedded.md)), **Zenoh**, or **ROS 2**.

**After each finished step:** update this file (remove the finished step, record results in `docs/robotics-history.md`), update [Features.MD](Features.MD), commit, and note whether the next step fits in the same session.

## Architecture

```text
Robot Descriptions & Assets (ASSET_DOC cooker)
  URDF · SDF · MJCF · OpenUSD Physics/Articulation schemas → articulated .y_scene + ASSET_MEMORY_FOOTPRINT
        ▼
Deterministic Multi-World Simulation (YWORLD + YPHYSICS_WORLD, attach_gpu = false for headless)
  ├── Articulated joints + PD / PID / velocity / torque actuators + safety limits & E-stop watchdog
  ├── Simulated Sensors (Gaussian noise, bias drift, latency buffers, fixed sample rates):
  │     IMU (accel/gyro) · joint encoders · contact force/torque · LiDAR (raycast/compute) · RGB-D camera
  ├── Domain Randomization & Microsecond Snapshot Reset (100+ parallel headless worlds)
  └── Control & Learning:
        IK (yanim_ik + Jacobian DLS) · Motion Planning (RRT*/PRM + roadmap-navigation.md)
        Zero-Python RL Training Loop (PPO/SAC via roadmap-ai.md on Vulkan/WebGPU)
        ▼
Unified YROBOT_HW_INTERFACE (identical controller code in sim and on real hardware!)
  ├── Sim Adapter (reads/writes YPHYSICS_WORLD articulated robot)
  └── Real Hardware Plugins (all opt-in!):
        ├── YHAL Buses (SocketCAN · Serial/UART · SPI/I2C · GPIO — Pi / Jetson / MCU)
        ├── MAVLink (drones / autopilots)
        ├── Zenoh bridge (-Drobotics-zenoh=true)
        └── ROS 2 / DDS bridge (-Drobotics-ros2=true)
        ▼
Digital Twin & Editor Robotics Dashboard (editor_lib on ywmaa_ui)
  live 3D pose · LiDAR point clouds · camera feeds · joint/torque plots · PID tuning · replay · E-stop
```

## Constraints

- **Identical sim & real controller boundary:** Control code talks only to `YROBOT_HW_INTERFACE` (joint positions/velocities/efforts, sensor frames, timestamps, safety flags) — switching between simulation and real hardware swaps the backend, not the controller.
- **Safety first on real hardware:** Every actuator output passes through hard joint-limit clamps, torque/velocity caps, heartbeat timeout hold, and software E-stop before reaching any hardware bus.
- **Zero-global deterministic multi-world sim:** Supports 100+ parallel headless environments on one workstation with bit-exact resets and reproducible domain randomization seeds.
- **Strictly opt-in middleware:** ROS 2, Zenoh, and MAVLink sit behind pure-C plugin seams (`-Drobotics-ros2=true`, `-Drobotics-zenoh=true`, `-Drobotics-mavlink=true`), keeping core engine builds lean and dependency-free.
- **Zero steady-state allocations in control loops:** Control ticks run at deterministic fixed rates (e.g., 100 Hz – 1 kHz) inside pre-allocated arenas.

## Steps

Each step fits roughly one session.

### 1. Robot Description Importers (`URDF`, `SDF`, `MJCF` → `ASSET_DOC`)
- **Scope:** Add importers turning standard `URDF` (and initial `SDF` / `MJCF`) robot XML descriptions into `ASSET_DOC` and articulated `.y_scene` assets — importing links, visual/collision meshes, inertias, center of mass, joint types (`revolute`, `continuous`, `prismatic`, `fixed`), limits, efforts, and sensor mount frames, with bytes tracked in `ASSET_MEMORY_FOOTPRINT`.
- **Files:** `tools/asset_cooker/plugins/urdf_plugin.{h,c}`, `sdf_plugin.c`, `mjcf_plugin.c`, tests with sample arms/quadrupeds/rovers.
- **Watch out:** Convert robotics Z-up right-handed frames cleanly into YwmaaEngine's canonical Y-up meters (preserving exact inertia tensors across basis rotation!).
- **Done when:** Standard sample arm, differential-drive rover, and quadruped URDFs import cleanly and spawn upright with accurate joint axes, limits, and inertias.

### 2. Articulated Joints, Actuators & Safety Watchdog (`YROBOT_HW_INTERFACE`)
- **Scope:** Define `YROBOT_HW_INTERFACE` (sim & hardware shared ABI), add `RobotArm` / `JointActuator` reflected components (`YPROPERTY_DESC`) supporting position **PD/PID**, velocity, and torque modes over `YPHYSICS_WORLD` (plus a seam for an optional Featherstone/MuJoCo-style solver behind `YPHYSICS_PLUGIN`), and enforce joint/torque/velocity limits, heartbeat timeout hold, and software E-stop.
- **Files:** `engine/src/robotics/{yrobot_hw,yrobot_actuator,yrobot_watchdog}.{h,c}`, tests.
- **Watch out:** Clamp integral windup in PID controllers and verify E-stop zeroes/holds torque on the very next tick even if the planner stalls.
- **Done when:** A simulated manipulator holds targets stably under PD/PID control, obeys limits under overload, and trips cleanly on simulated heartbeat loss.

### 3. Simulated Sensor Suite (IMU, Encoders, Contact Force, LiDAR, RGB-D)
- **Scope:** Implement deterministic fixed-rate sensor modules with configurable Gaussian noise, bias drift, dropout, and ring-buffered latency:
  - **Encoders & Contact Force / Torque:** direct joint & foot/gripper readings from `YPHYSICS_WORLD`.
  - **IMU:** linear acceleration (incl. gravity) and angular velocity in sensor frame.
  - **LiDAR (2D/3D):** multi-beam raycast sweeps (CPU physics or GPU compute pass) producing point clouds.
  - **RGB-D Camera:** offscreen viewport color + linear depth buffer readback.
- **Files:** `engine/src/robotics/sensors/{yrobot_imu,yrobot_lidar,yrobot_rgbd,yrobot_contact}.{h,c}`, tests.
- **Watch out:** Keep noise RNG per-world and explicitly seeded so RL runs and digital-twin replays remain deterministic.
- **Done when:** Each sensor streams realistic timestamped readings with verified noise/bias statistics and debug-line point-cloud/frustum visualization.

### 4. Domain Randomization & 100-World Headless RL Environment API
- **Scope:** Wrap parallel headless `YWORLD` + `YPHYSICS_WORLD` instances (deterministic Jolt mode & binary snapshot resets are already done in [Physics Step 7](physics-history.md): `-Dphysics-deterministic=true`, 378k steps/s & 6,316 resets/s across 100 worlds) behind a clean batched Gym/Isaac-style C API (`yrobot_env_step`, `yrobot_env_reset`, observations/actions/rewards/dones) with per-episode domain randomization (friction, mass, inertia, motor strength, sensor noise, latency, visual lighting) and microsecond binary snapshot resets — wired directly to [roadmap-ai.md](roadmap-ai.md) Step 7 PPO trainer.
- **Files:** `engine/src/robotics/yrobot_env.{h,c}`, `samples/robotics_rl/`.
- **Done when:** A 100-world headless locomotion/balance task steps and resets cleanly in pure C/Vulkan with zero Python/CUDA bridge, reporting steps/sec and peak RAM.

### 5. Kinematics, Trajectory Smoothing & Joint-Space Motion Planning
- **Scope:** Extend `yanim_ik` with damped-least-squares **Jacobian multi-DOF IK** (supporting arbitrary serial arms with joint limits), add minimum-jerk / cubic-spline trajectory generators, and add collision-checked joint-space planners (**RRT\*** / **PRM**) reusing `YPHYSICS_WORLD` overlap checks.
- **Files:** `engine/src/robotics/{yrobot_ik,yrobot_trajectory,yrobot_planner}.{h,c}`, tests.
- **Watch out:** Handle singularities gracefully via damping and limit iteration counts so real-time loops remain bounded.
- **Done when:** A 6-DOF arm plans a collision-free pick-and-place trajectory around obstacles and tracks it smoothly under PID control.

### 6. Real Hardware Drivers (SocketCAN, Serial/UART, MAVLink) via `YHAL`
- **Scope:** Implement `YROBOT_HW_INTERFACE` hardware adapters running on Raspberry Pi / Jetson (via `YHAL` from [roadmap-embedded.md](roadmap-embedded.md)) talking to real brushless/servo actuators over **SocketCAN** (e.g., CANopen / MIT-style FOC protocols) and **Serial/UART**, plus optional **MAVLink** (`-Drobotics-mavlink=true`) for drones/autopilots, with real-time deadline jitter logging.
- **Files:** `robotics_hw/{can_driver,serial_driver,mavlink_bridge}.{h,c}`, loopback tests (`vcan0` / PTY).
- **Done when:** The exact same controller loop switches between sim and loopback `vcan0` hardware with zero code changes and trips watchdog hold on dropped frames.

### 7. Zenoh & ROS 2 Middleware Bridge Plugins (`-Drobotics-zenoh`, `-Drobotics-ros2`)
- **Scope:** Add optional pure-C plugins publishing/subscribing standard robotics topics (`/tf`, `JointState`, `LaserScan`/`PointCloud2`, `Image`, `Imu`, `Twist` commands) over **Zenoh** (tiny, peer-to-peer, great over Wi-Fi/WAN) and **ROS 2 / DDS** (interop with existing ROS 2 tooling like RViz/Nav2).
- **Files:** `robotics_zenoh/`, `robotics_ros2/`, `build.zig`.
- **Watch out:** Keep heavy ROS 2/DDS headers completely isolated behind opt-in plugin flags so default engine builds stay fast and clean.
- **Done when:** A simulated rover streams `/tf`, `LaserScan`, and `Imu` to external Zenoh/ROS 2 tools and responds to incoming `Twist` commands cleanly.

### 8. Digital Twin & Editor Robotics Dashboard
- **Scope:** Add a Robotics dock panel inside `editor_lib` ([roadmap-editor.md](roadmap-editor.md)) showing live 3D robot pose (sim or hardware via telemetry/Zenoh), LiDAR point clouds, RGB-D camera feeds, joint/torque/PID plots (`ui_custom_canvas`), live PID gain tuning, `input_record`-style replay scrubbing, and a prominent **E-stop** button.
- **Files:** `editor_lib/src/panel_robotics.{h,c}`.
- **Done when:** Replaying a recorded run or connecting to a live `vcan0`/Zenoh rover displays synchronized 3D state, sensors, and plots with responsive PID tuning and working E-stop.

## Later / Backlog (Post-v1)

- **GPU-batched massively parallel physics:** 10k+ parallel envs directly on Vulkan/WebGPU compute shaders.
- **Full OpenUSD Physics schema round-trip:** export/import articulation, drive, and sensor schemas via [roadmap-assets.md](roadmap-assets.md) Step 8.
- **SLAM / Visual-Inertial Odometry integration:** hook live/sim camera + IMU streams into mapping modules.
- **Hardware-in-the-loop (HIL) CI rigs:** automated overnight regression tests running real controllers against simulated and physical hardware.

## Decisions

- **Full sim-to-real stack** (owner, 2026-12-25): `URDF`/`SDF`/`MJCF`/`USD` import, articulated joints + PD/PID/torque actuators, simulated sensors (IMU, encoders, contact, LiDAR, RGB-D), zero-Python RL loop with [roadmap-ai.md](roadmap-ai.md), `YHAL`/MAVLink/Zenoh/ROS 2 bridges, and Editor digital-twin dashboard.
- **One `YROBOT_HW_INTERFACE` + opt-in middleware plugins** (owner, 2026-12-25): identical control code runs in sim and on real hardware with mandatory safety watchdogs/E-stop; ROS 2, Zenoh, and MAVLink stay strictly opt-in plugins.
