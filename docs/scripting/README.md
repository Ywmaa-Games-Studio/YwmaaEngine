# Scripting

How to write your game's own code: components that show up in the editor, and what happens while the game is played.

You can read these pages in two places. They are the same files:

- In the editor: press **F1**, and type what you are looking for.
- In the engine's folder: `docs/scripting/`.

## Guide

Read it in this order the first time. Each page has a whole program that you can copy.

1. [First steps](first-steps.md): make a project, build its code, and play it. About 10 minutes.
2. [A first component](first-component.md): something that you can add to entities, with values in the Inspector.
3. [Start, update and stop](start-update-stop.md): when your code runs, and what the engine gives it.
4. [Input](input.md): keys, mouse and gamepads.
5. [Scenes and entities](scenes.md): find, make and remove entities while the game runs.
6. [Physics](physics.md): things that fall and bump into each other, and areas.
7. [Characters](characters.md): a player that walks, jumps and crouches.
8. [Sound](sound.md): music, and sounds that come from where things are.
9. [Animation](animation.md): characters that stand, walk and run, and steps that are heard.
10. [Menus and score](menus.md): a start menu, a pause, the end, and starting again.
11. [Systems on several cores](systems.md): for games with thousands of things.
12. [Finding mistakes](finding-mistakes.md): messages, lines in the world, crashes, and the usual mistakes.

[The same in Zig](zig.md): everything above works in Zig too.

[WebAssembly (C, Zig, Rust)](wasm.md): sandboxed `.wasm` gameplay scripts with WAMR on native/Android/Quest and native `WebAssembly` on Web.

[YScript](yscript.md): the engine's own typed scripting language (`.yscript`) with lossless formatting, flat CFG `YSCRIPT_IR`, bytecode VM, reflected `var` properties, and instant hot-reload.

[Mods](mods.md): `mod.yproj` manifests, capability sandboxing, dependency resolution, and priority-stacked `.ypak` asset overrides.

## Reference

[All components, functions and types](reference/README.md), to look something up. In the Inspector, the **?** of a component opens its page.

## Which languages there are

| Language | |
|---|---|
| C | Works. The guide uses it |
| Zig | Works. See [The same in Zig](zig.md) |
| YScript, the engine's own language | Works. See [YScript](yscript.md) |
| Visual scripts, made of blocks and lines | Works (live bi-directional view over `.yscript`). See [YScript](yscript.md#visual-script-graph) |
| WebAssembly (`.wasm`) from other languages | Works (C, Zig, Rust). See [WebAssembly](wasm.md) |
