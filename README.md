# Kerosene Mandy Mod (NSFW)

## Fixes and Mandy MOD

- **Choose Lucia's appearance.** In **Home → Mandy MOD → Model**, select **Classic Mandy**, **Vicky**, or any named entry from **Peds → Saved Models**. Select **Enable** to apply it. With the mod enabled, changing the selection equips it immediately and remembers it for the next launch. Saved entries use their saved outfit, including changes made with **Save Current**. An existing installation starts with Classic Mandy until you pick another model. If the story prevents switching, the request stays pending until you can select Lucia.
- **Keep playing after a restart.** Enable is remembered for the next launch. Once Mandy is equipped, you can switch to Jason normally. **Disable** restores Lucia's previous outfit, including a custom appearance. If you disable while playing Jason, restoration waits for Lucia.
- **Movement and hotkeys.** The ViceHook input change lets movement and gameplay keys through while Kerosene is open. F1 opens Kerosene by default in LarpCity. On compatible LarpCity builds, the HUD shows whether F5 selected automatic controls or on-foot controls.
- **Wardrobe and saved models.** Wardrobe changes verify the equipped pieces and attempt to restore the previous outfit when a combination fails. In **Home → Peds**, save a named model and outfit, then load, rename, update or delete it in **Saved Models**.
- **Player and vehicle controls.** Player includes Infinite Focus, Body Fat and Muscle. The optional [LarpCity F10 profile](controls/Import-F10.ini) binds crouch to Ctrl, Focus to Caps Lock and radio to O, leaving Q available for the excavator bucket. Import it from LarpCity's F10 settings to use these bindings.
- **Selected fixes in 0.9.0-mandy.2.** Teleports to map locations and waypoints wait for terrain or water to load. Vehicle Spawner checks for clearance, removes factory trackers where the game allows it, and saves the police equipment when you capture a vehicle. Bodyguards stay on your side after accidental hits. The menu also reads the controller shortcut directly in fullscreen. These fixes come from [Kerosene 0.9.1-alpha](https://github.com/ACDevkit/Kerosene/releases/tag/v0.9.1-alpha) and [0.9.2-alpha](https://github.com/ACDevkit/Kerosene/releases/tag/v0.9.2-alpha).

## NSFW wardrobe

Open **Home → Wardrobe** for the active character or **Home → Peds → Wardrobe** from the Peds menu. These controls use the game's body components. Availability depends on the character model, and clothing can cover an equipped part.

After **Take Off Everything**, a female model with an empty nipple slot automatically gets **Force Lucia Nipples**. You can turn it off in Wardrobe. The check uses the visible model, including appearances applied to a story protagonist, and respects an existing piece or manual override.

| Menu option | What it does |
| --- | --- |
| **Take Off Everything** / **Restore Body Parts** | Remove detachable clothing and accessories, or recover missing body parts from the character's own appearance while keeping the current clothes and physique. On Jason, removing clothes also tries to recover his genital component unless you explicitly hid it. |
| **Genitals** / **Add Penis** | **Genitals** shows **Visible**, **Hidden** or **Not equipped**. Select it to toggle an equipped part. If the slot is empty, use **Add Penis** on a supported model. Vicki can use Jason's component. |
| **Force Penis** / **Force Custom Penis** | Keep Jason's genital component equipped through outfit changes, or use **Left/Right** on the custom selector to choose one of four in-game variants. Select the active preset again or choose **Off** in the custom selector to restore the previous component. |
| **Add Nipples** / **Force Lucia Nipples** / **Force Vicky Nipples** | Equip the model's own component where available, or apply Lucia's or Vicki's version to the character's existing skin. |
| **Force Custom Nipples** | Use **Left/Right** to choose one of five in-game variants. A custom selection replaces the named preset for that slot. **Off** restores the previous component. The chest and genital selectors work independently. |

If a model rejects a custom variant, the selector marks it **(unavailable)**.

## Build and install

This is a Windows x64 story-mode plugin. The supported game build is **1794606036** (1.0.2.1). You need an existing ViceHook installation and an appropriate LarpCity setup. The plugin uses the model assets from your own installation.

1. Install Visual Studio 2022 or newer, or its Build Tools, with **Desktop development with C++**.
2. From the repository root, run `build.bat`. The output is `build\Kerosene.asi`. The headers and export list for the build are in `sdk\vicehook`.
3. With the game closed, copy the ASI into the LarpCity `mods` directory alongside `ViceHook.dll`. Merge the contents of `data\` into `mods\Kerosene\`. Existing personal outfits, saved models and settings belong in that directory.
4. Load a Story Mode save, open the menu and choose **Mandy MOD → Enable**. The setting is off on a fresh install and is stored in `mods\Kerosene\mandy-mod.ini` together with the outfit needed for Disable.

### In-game verification

Tested in free roam on LarpCity 1.2.4 with ViceHook 0.3.2. Starting on Jason, **Enable** switched to Lucia's story profile and equipped classic Mandy. **Disable** restored the original model and all 32 outfit components in the test save. A separate launch with the preference already enabled loaded Mandy automatically.

### ViceHook movement fix

If you already use the patched ViceHook, keep that installation. To build the input change from source, start with [ViceHook at e64ffc9](https://github.com/0x000NULL/vicehook/tree/e64ffc95e5463583f800a0875e4b1e807792f47c). Copy the two files under `vicehook-overlay\src\` and `vicehook-overlay\sdk\inc\` into the matching directories of that checkout. Follow its CMake build instructions and use the resulting `ViceHook.dll`. The F5 indicator reads the LarpCity mouse input mode messages from `logs\play.log.err`. The host must enable the `larp_hle::modules::gameinput::mouse=info` log filter for the indicator to appear.

## Credits and licensing

This fork builds on [Kerosene by ACDevkit and contributors](https://github.com/ACDevkit/Kerosene). The project source retains its [MIT license](LICENSE). The [ViceHook SDK](sdk/vicehook/LICENSE) and [input integration](vicehook-overlay/LICENSE) retain their upstream notices. Native database attribution and terms appear in the [SDK notice](sdk/vicehook/NOTICE.md) and [CC BY 4.0 license](sdk/vicehook/data/LICENSE-nativedb). The wardrobe tables map identifiers to labels and outfit components. Game models, textures and animations come from the installed game.
