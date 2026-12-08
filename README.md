# Kerosene Protagonist Extra

A Kerosene fork for GTA VI Story Mode on LarpCity. Protagonist Mod lets you play story Lucia with Vicky’s or Mandy’s face, skin and body proportions. Lucia remains the character the story controls. Her wardrobe, mirror and character switch are still available. The fork also includes an optional NSFW wardrobe menu.

## Play as Lucia with Vicky’s or Mandy’s appearance

1. Load a Story Mode save and switch to Lucia. Press **F1** in LarpCity to open Kerosene.
2. Open **Home → Protagonist Mod** and select **Vicky** or **Mandy**. **Requested** means the change is queued. **Active** means the selected appearance is applied. You can switch between the two here.
3. Use the **in-game wardrobe** for clothes and accessories and the **mirror** for hair, brows, lashes and makeup. The fitting-room preview uses the selected body so you can see how clothes fit before leaving.
4. To change proportions, open **Home → Player → Body Fat** or **Muscle**, choose a level and select **Apply Body Fat** or **Apply Muscle**. Each appearance remembers its own settings. **Restore Original** in either menu resets that setting.

**Switching characters and restarting.** When you switch to Jason, Protagonist Mod waits for Lucia. When you return to her or load your next session with the mod enabled, it reapplies your selection. Kerosene stores the selection and physique settings in `mods\Kerosene\protagonist-mod.ini`.

**Returning to Lucia.** Choose **Home → Protagonist Mod → Disable** to restore Lucia’s original appearance with her current clothing and grooming. If you used the older **Mandy MOD**, use **Protagonist Mod** for new selections.

Tested on **LarpCity 1.2.6-rc.1** with game build **1.0.2.1**. Testing covered body switching, the fitting room, mirror choices and physique changes. Coverage of story missions and cutscenes is still partial.

## Player menu and wardrobe fixes

- **Player menu (0.9.0-mandy.22).** Open **Police** for wanted levels and Criminal Profile, **Money** for cash and BuckMe, or **Movement & Camera** for noclip, first person and movement controls. **Infinite Focus**, **Body Fat** and **Muscle** are on the main Player page.

- **Switching out of NPC outfits (0.9.0-mandy.21).** The wardrobe reloads the original clothing bundle when the game omits borrowed garments from its copy of the current outfit. This lets you switch away from outfit `0354BF5D` and return to it. The leggings and hoodie outfit also accepts the game's automatic shoe adjustment.
- **Wardrobe bundles and leggings (0.9.0-mandy.20).** Choosing another entry in **Game Outfit Bundles** removes the previous outfit’s helmet, jacket and other garments. **Other Game Bundles** holds component sets without identified clothing. Outfit verification accepts the game’s fitted states for leggings, shoes and hair under headwear.
- **Mirror and outfit bundles (0.9.0-mandy.19).** The native mirror controls hair, hair colour, brows and lashes. In a live test, Lucia’s ponytail and all four layers of the 90s Neutral makeup stayed equipped through Vicky → Mandy → Vicky. The wardrobe accepts a bundle when its new dress covers an older top. Outfit `04DD623E` was verified on Mandy with all three requested pieces.
- **Kerosene wardrobe with Protagonist Mod (0.9.0-mandy.18).** Clothing and accessory changes can resolve Mandy’s or Vicky’s face while fitting Lucia’s wardrobe items. Model outfits retain the active protagonist body and its weight and muscle settings.
- **Muscle for Vicky and Mandy (0.9.0-mandy.17).** In **Player → Muscle**, select a level and choose **Apply Muscle**. The list shows the levels the game supports at the current body fat. Each model saves both settings independently. **Restore Original** in either menu restores that setting while keeping the other.
- **Body Fat for Vicky and Mandy (0.9.0-mandy.16).** Open **Player → Body Fat**, choose **Low**, **Medium**, **High** or **Maximum** and select **Apply Body Fat**. Each appearance remembers its own weight. **Restore Original** returns the selected character to her authored proportions. The older Mandy MOD is disabled.
- **Native wardrobe preview (0.9.0-mandy.15).** The fitting room applies the selected protagonist appearance to its visible preview actor when you try on a garment. Vicky was visually verified while trying on another shirt.
- **Body proportions (0.9.0-mandy.14).** Protagonist Mod now equips the original regional body-shape components for Vicky (9) and Mandy (12). The previous build skipped these components when combining the chosen appearance with Lucia's clothes. **Disable** restores Lucia's saved body shape.
- **Vicky on Lucia (0.9.0-mandy.11).** The shop haircut “Long Wavy & Choppy Bangs” can cause the game to restore Lucia’s face and body while Vicky’s clothes stay equipped. Loading that haircut on this pairing now equips Vicky’s own straight long bob with the selected dye. The original hairstyle stays in the named save.
- **Keep your appearance during scripted activities.** Kerosene prepares the equipped outfit before a home activity, repairs a missing head and waits for an intermediate costume change to settle. It also checks Vicky’s eyes, torso and legs when a script changes her body.
- **Movement and hotkeys.** The ViceHook input change lets movement and gameplay keys through while Kerosene is open. F1 opens Kerosene by default in LarpCity. On compatible LarpCity builds, the HUD shows whether F5 selected automatic controls or on-foot controls.
- **Wardrobe and saved models.** Wardrobe changes verify the equipped pieces and attempt to restore the previous outfit when a combination fails. In **Home → Peds**, save a named model and outfit, then load, rename, update or delete it in **Saved Models**.
- **Player and vehicle controls.** Player includes Infinite Focus, Body Fat and Muscle. The optional [LarpCity F10 profile](controls/Import-F10.ini) binds crouch to Ctrl, Focus to Caps Lock and radio to O, leaving Q available for the excavator bucket. Import it from LarpCity's F10 settings to use these bindings.
- **Selected fixes in 0.9.0-mandy.2.** Teleports to map locations and waypoints wait for terrain or water to load. Vehicle Spawner checks for clearance, removes factory trackers where the game allows it, and saves the police equipment when you capture a vehicle. Bodyguards stay on your side after accidental hits. The menu also reads the controller shortcut directly in fullscreen. These fixes come from [Kerosene 0.9.1-alpha](https://github.com/ACDevkit/Kerosene/releases/tag/v0.9.1-alpha) and [0.9.2-alpha](https://github.com/ACDevkit/Kerosene/releases/tag/v0.9.2-alpha).

## NSFW wardrobe

Open **Home → Player → NSFW** for the active character. The same **NSFW** submenu is also available from **Wardrobe** on the Home and Peds menus. These controls use the game's body components. Availability depends on the character model, and clothing can cover an equipped part.

After **Take Off Everything**, a female model with an empty nipple slot automatically gets **Force Lucia Nipples**. You can turn it off in **NSFW**. The check uses the visible model, including appearances applied to a story protagonist, and respects an existing piece or manual override.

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
4. Load Lucia in Story Mode, open **Home → Protagonist Mod** and choose **Vicky** or **Mandy**. The plugin saves the selection in `mods\Kerosene\protagonist-mod.ini`.

### In-game verification

On LarpCity 1.2.6-rc.1, switching Vicky → Mandy → Vicky equipped each character's complete regional shape on story Lucia while keeping the same 20 other outfit components. The silhouette difference was visible in the same clothing. Body Fat was tested at Low and Maximum on both Vicky and Mandy. Both kept all 22 other outfit pieces and their original 9 and 12 regional controls respectively. Restore Original removed the weight override on each.


### ViceHook movement fix

If you already use the patched ViceHook, keep that installation. To build the input change from source, start with [ViceHook at e64ffc9](https://github.com/0x000NULL/vicehook/tree/e64ffc95e5463583f800a0875e4b1e807792f47c). Copy the two files under `vicehook-overlay\src\` and `vicehook-overlay\sdk\inc\` into the matching directories of that checkout. Follow its CMake build instructions and use the resulting `ViceHook.dll`. The F5 indicator reads the LarpCity mouse input mode messages from `logs\play.log.err`. The host must enable the `larp_hle::modules::gameinput::mouse=info` log filter for the indicator to appear.

## Credits and licensing

This fork builds on [Kerosene by ACDevkit and contributors](https://github.com/ACDevkit/Kerosene). The project source retains its [MIT license](LICENSE). The [ViceHook SDK](sdk/vicehook/LICENSE) and [input integration](vicehook-overlay/LICENSE) retain their upstream notices. Native database attribution and terms appear in the [SDK notice](sdk/vicehook/NOTICE.md) and [CC BY 4.0 license](sdk/vicehook/data/LICENSE-nativedb). The wardrobe tables map identifiers to labels and outfit components. Game models, textures and animations come from the installed game.
