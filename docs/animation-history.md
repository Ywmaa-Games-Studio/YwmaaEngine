# Animation History

Finished steps of the animation system. For what comes next, see [roadmap-animation.md](roadmap-animation.md). How characters get from glTF files to the screen is in [renderer-history.md](renderer-history.md#skeletal-animation-drawing).

## Parts of steps 1 and 3: animations in scenes (2026-12-27)

- **Component:** `Animator` (`clip`, `speed`, `is_looping`, `plays_at_start`), edited in the Inspector and saved in `.y_scene`. The clip is a name, so it stays right when the model gets more of them.
- **Playing ([scene_animation.h](../engine/src/scene/scene_animation.h)):** Beside a scene tree, as `scene_physics.h` and `scene_audio.h` are. `GAME.animation` gives it to scripts: play with a fade, stop, pause, jump in time, and ask what plays and whether it has ended. A looping clip that plays already goes on when it is played again, so a script can say in every frame what should play.
- **Fades:** The player knows two clips. When a third one begins during a fade, it fades from what is seen at that moment, so nothing jumps.
- **Events:** A time, a name, and a sound with a volume if wanted. They belong to the clip and are written in the model's `.import` file (`anim:Walk.events`), edited in the Inspector of the model, and cooked into the `.y_model`. Each is told once per round, however the time is divided, also backwards and in steps of several rounds. The sound is played where the entity is, with the settings of its AudioSource if it has one.
- **For own programs:** [animation_clip.h](../engine/src/systems/animation_clip.h) makes, copies and changes clips in code. `scene_animation_clips_set` plays them on an entity, `scene_animation_pose_callback_set` changes each pose before it is drawn, `scene_animation_joint_matrix_get` says where a joint is, and `render_scene_instance_pose_set` shows any pose without a scene.
- **Time without a renderer:** The Animators keep the time themselves and give the renderer finished matrices. So events and joints work on a server and in tests, and a hidden character goes on. Poses are made on all cores, and only for those that are drawn or asked for.
- **Editor:** The clip is chosen from those of the model. Below it, ▶ shows it in the Viewport, with a slider for the time. The scene isn't changed by that.
- **Testbed:** `--character-course` has a character from [KayKit](https://www.kaylousberg.com) (CC0) that stands, walks, runs, jumps and lands, with steps that are heard. The camera is behind it, and in VR still in its head. The rows of `--characters=<N>` use Animators too.

**Compared with Unity, Godot, Unreal and Bevy:**

| | Unity | Godot | Unreal | Bevy | Here |
|---|---|---|---|---|---|
| Playing one clip | An `Animator` with a graph; the older `Animation` component without | `AnimationPlayer` with a list of its own | `Play Animation` on the mesh, or a graph | `AnimationPlayer`, always with a graph | `Animator` with a clip of the model. A graph becomes a property of it |
| Fading | `CrossFade` | `play(name, blend)` | Montages, or in the graph | `AnimationTransitions` | `scene_animation_play(…, fade)` |
| Events | In the clip, call a function by its name | A track that calls a method | Notifies in the clip, one kind plays a sound | In the clip, sent to observers | In the clip, a list to read each frame, with a sound if wanted |
| Changing the pose in code | `LateUpdate` or animation jobs | `SkeletonModifier3D` | Nodes in the graph | Systems after the animation | A callback after the clips |

**Checked (2026-12-27):**

| What | Result |
|---|---|
| Unit tests of scenes with animations | 5 new ones: playing, fading and ending, events forwards, backwards and over several rounds, own clips and poses, many at once without allocations, and a scene file |
| `zig build test-animation`, ReleaseSafe and Debug, with and without threads | 6/6 each |
| Linux, `--character-course`, with screenshots and recorded from a silent output | The character stands, runs where it goes, jumps and lands. A step is heard every 0.36 s when running, as the events say |
| The editor by script, with screenshots | Choosing a clip, ▶, pause and the slider for the time. Adding an event to a model and importing it again |
| 100 and 1,000 characters on a PC, against the player of the renderer alone | No difference larger than between two runs of the same |
| 100 characters on a phone (Mali-G610), old and new in turns | 22.5 and 22.1 ms per frame before, 22.6 and 22.4 ms now |
| `--character-course` on the phone | The character stands on the course as on the PC, in a screenshot. Not moved, and not listened to |
| Pictures, and `--stress-swap=2` and `--stress-rebuild=2` with the course and with 100 characters | All the same in Release and Debug, no failures, nothing leaked |
| Windows, web and Quest | They build. Not tried yet |

**Known limits:** During a fade only the clip that comes in tells its events, and a clip without length tells none. If two clips turn a joint about half a turn away from each other, the shorter way can change during the fade, and the joint jumps; the front paws of the fox do so between Walk and Run. Parts of a model that hang on a joint without being skinned don't follow it yet. Characters far away are animated as often as near ones.
