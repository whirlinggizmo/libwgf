# Wardens grades: c.003

| # | item | grade | seen |
|---|---|---|---|
| 1 | Window 1280 x 720, resizable; arena framed, HUD at edges | met | main.c:1919-1921 sets size and resizable; presentation EXPAND 1280x720 (1632); the HUD is placed from `wgf_presentation_get_visible` (1451); the camera pulls back on a narrow window (1549) |
| 2 | Title: name, best, Play, Quit, warden idling and turning | met | title.png: "Wardens", "Best: 0:07", Play and Quit on skinned buttons, the warden whole in the Adventurer outfit, standing in Idle with the sword in her right hand; turns at 0.5 rad/s (1566) |
| 3 | Play fullscreen; Quit ends | met | main.c:1360-1364 requests fullscreen on Play, `wgf_app_quit` on Quit |
| 4 | Pause: Esc/P, Resume, Restart, Title, volume slider, saved | met | pause.png: Paused panel, Resume, Restart, Title, "Volume: 80%" and a slider; Esc/P at 1281; slider 0-100 (1384); `save_settings` writes best and volume (229-235) |
| 5 | Game over screen | met | late.png/play-later.png: "Time survived: 0:08", "Level 1", "Enemies defeated: 3", "New best!", Restart and Title (1427-1441) |
| 6 | Ground 40 x 40 grid, low walls nothing passes | met | 40 m plane with a shader grid (1690, ground.glsl); wall models at +/-20.5, 0.4 high (1707-1724); warden, enemies and shots clamped or removed inside +/-20 (814, 929, 940); grid in the play shots, walls in title.png |
| 7 | Camera 55 deg from 14 m, smooth; sun and fill | met | main.c:1549-1555 places the camera 14 m out at 55 deg and eases it at exp(-6 dt); a directional sun with shadows and a directional fill from above (1669-1682) |
| 8 | Warden from four Adventurer parts, animated together | met | four `Adventurer_*` models, each given Animations.glb and played together (316-345, 389-402); she looks whole and correct in title, play and move |
| 9 | Moving: keys, stick, 5 m/s, no faster diagonal, faces movement | met | main.c:1212-1223 reads WASD, arrows and the left stick; normalized past length 1 and moved at 5 m/s on the tick's dt (805-816); move.png shows her running and facing right with D held |
| 10 | Touch stick | met | main.c:1245-1274: the stick starts where a press lands off the buttons during play, gives a stick-like vector, and clears on release; it is drawn at its origin (1520-1530) |
| 11 | Touch buttons | met | pause button at the top right and switch at the bottom right once she has the gun (1196-1203, 1246-1249); a press on either never starts the stick; menus use wgf_ui, which takes taps |
| 12 | Animations: Idle, Run, attack, HitRecieve, Death | met | `warden_pick_anim` (452-461) picks Death, HitRecieve, Slash or Shoot, Run, Idle; enemies play Run, HitRecieve and Death (661, 644, 867); Idle in title.png, Run in move.png and on the enemies |
| 13 | Attack from the waist up while moving | met | `do_attack_anim` plays a layer from the `Abdomen` bone while moving (347-357, 676-678), and Run stays the base; move.png shows her running normally |
| 14 | Blends over 0.2 s | wrong | the warden's base changes blend 0.2 s (460), but her attack layer while moving fades in over 0.1 s (355), and enemies blend into HitRecieve and Death over 0.1 s (644, 661) |
| 15 | Materials as authored | met | the warden's parts keep their glTF materials (no override in `make_part`); title.png shows skin, cloth, leather and the steel sword shaded differently |
| 16 | Weapon in right hand, following it | met | Sword.glb's `Sword` node is moved under the body's `Middle1.R` (374-387); title.png has the sword in her right hand, play.png and move.png keep it in that hand through Idle and Run |
| 17 | Sword: 0.8 s, 2 m, 120 deg, 10 damage | met | main.c:716-743: reach 2 m (+0.5 per Long reach), dot >= 0.5 (a 120 deg arc), 10 damage (+5 per card), cooldown 0.8 s; it strikes when an enemy is in the arc |
| 18 | Gun: 0.5 s, 12 m, 90 deg, glowing sphere 20 m/s, first hit, 6 | met | main.c:744-782 and 934-954: nearest within 12 m with dot >= 0.7071, an unlit yellow sphere at 20 m/s, removed on its first hit for 6 damage, cooldown 0.5 s |
| 19 | Both weapons: last picked held, Q/shoulder switch | met | Gun card sets `held = WP_GUN` (1038-1042); Q or either bumper switches (1284-1289) |
| 20 | Health 100, bar above her head | met | maxhp 100 (1121); play.png and move.png show a green bar over her head, drawn flat to the screen at her head's projected point (1496-1507) |
| 21 | Enemies: other outfits' parts, red, running | met | each variant merges non-Adventurer parts (1804-1817), tinted (255,80,80) (552); play, move and crowd shots show red figures in mixed outfits mid-Run, posed normally |
| 22 | Spawning at edge, out of view, 2.5 m/s, pushing apart | met | `edge_point` on the edge and `in_view` tried 14 times (573-608); 2.5 m/s straight at her (886-892); pair push under 0.8 m (898-925); crowd.png shows 200 spread out, not stacked |
| 23 | Contact 8/s; health 20 +5/min; HitRecieve, Death, sink | met | 8 per second while within 0.95 m (894); 20 + 5 per whole minute (560); HitRecieve on hit, Death on kill, sinks from 1.2 s and is gone at 2.1 s (870-876, 1588) |
| 24 | Waves: 5, +10 every 30 s, up to 200 | met | main.c:833: `min(200, 5 + 10 * floor(t / 30))` |
| 25 | Gems | met | dropped on a kill (646), a small green emissive crystal (a 2-ring, 4-segment sphere, scaled 0.22 by 0.36), spinning (963, 1594); pulled within 3 m (+1 per feet), 1 experience (967-976); not in view in any shot |
| 26 | Death bursts | met | 40 per kill (486), life 0.6 s fading to clear, gravity, added blending (1773-1786); 8 emitters of 250 = 2,000; none in view in the shots |
| 27 | Target ring | met | ring.glsl works from world xz, half-thickness 0.07, radius the sword's reach, pulse sin(2 pi t) (once a second); a thin blue ring around her in play.png and move.png |
| 28 | Spawn warnings | met | a red circle filling from the middle by the instance value the game sets to t/1 s (849), drawn by warn.glsl; enemy appears at 1 s (850-853); none in view in the shots |
| 29 | Hit flash | met | instance value 1 for 0.1 s on a hit (658-659, 878-880); enemy.glsl is lit and mixes toward white (cancelling the tint) on the skinned model, which keeps animating |
| 30 | Experience bar; 5 then +5 each level | met | bar along the top (1460-1463), partly filled in play-later.png; need 5, then 5 x level (1004-1005, 1114) |
| 31 | Level up: stop, three cards, picking | met | world paused and tick only in play (1027, 1847); crowd.png shows "Level 2! Choose one" with three skinned cards, each with icon, name and text and a Choose button, the first focused for keys and pad |
| 32 | The cards | met | main.c:998-1002, 1035-1043, 1059-1069: Sharper blade +5, Quick hands x0.85, Long reach +0.5, Gun only until owned, More bullets after the gun |
| 33 | Gear | met | an outfit she wears no part of (987-993, 1014-1022), named like "Medieval Legs" (crowd.png), its outfit icon; swapped when loaded with `wgf_model_sync_animation` (439); +10 max health, 10% armor, +0.5 m/s, +1 m pull (1046-1051) |
| 34 | Skins from panel.png and button.png, nine-sliced | met | panel and button set as skins with 16 and 14 px borders (1299-1333); title.png, pause.png and crowd.png show textured panels and buttons with crisp, unstretched corners |
| 35 | HUD | met | play.png: level number and experience bar at the top, time top left, "Defeated" and fps top right, four gear icons and the sword icon at the bottom, all drawn in screen space |
| 36 | Sound | met | slash, shot, hit, gem and level effects (741, 780, 468, 974, 1028); music streamed and looped on the music bus, set to 0.5 when paused (1175); master volume from the slider (1387) |
| 37 | Run options; same seed, same enemies | wrong | `--enemies` and `--seed` are read (1903-1905), and the random generator is made from the seed (1109). But `start_spawn` keeps drawing edge points until `in_view` says no (602-608), and `in_view` uses the camera, which moves on the frame's dt (1548-1551), not the tick. So two runs with the same seed at different frame rates can use up different numbers of draws and spawn different enemies |

Counts: met 35, wrong 2, missing 0, can't tell 0.
