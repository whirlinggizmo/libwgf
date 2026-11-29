# Grades: c.001

| # | item | grade | seen |
|---|---|---|---|
| 1 | Window 1280 x 720, resizable; arena framed, HUD at edges | met | main.c:1700-1702 set size and resizable; :1554 presentation EXPAND 1280x720; HUD placed from get_visible/get_safe_visible (:1198-1199) |
| 2 | Title: "Wardens", best, Play and Quit, warden idling and turning | met | title.png: WARDENS, "Best: 3:07", Play and Quit, the warden standing in idle, posed correctly; turned 0.7 rad/s (main.c:1436) |
| 3 | Play goes fullscreen; Quit ends | met | main.c:1327-1332 request_fullscreen(true) then start_game; Quit calls wgf_app_quit |
| 4 | Pause on Escape or P: Resume, Restart, Title, volume slider, saved with best | wrong | pause.png shows play still running (0:05, no panel) a second after Escape: main.c:1429 pauses on Escape, then the modal's own Escape in the same frame cancels it (:1353) and unpauses. P, the panel (:1336-1352) and the save (:192-198) are written |
| 5 | Game over: time, level, defeated, new best, Restart and Title | met | late.png/crowd.png: Game over, Time survived 0:10, Level 1, Enemies defeated 2, Restart, Title; "A new best!" at main.c:1393 |
| 6 | Ground 40 x 40 with a grid, low walls nothing passes | met | play shots: grid and low wall at the edge; plane 40x40 (:1511), draw_grid(40, 1.0) (:1452); warden and enemies clamped to 19.5 (:1054, :823), shots removed past the edge (:963) |
| 7 | Camera ~55 degrees from 14 m, smooth follow; sun and fill | met | main.c:1412-1415 eased follow, 14 m at 55 degrees; one directional sun (:1587) and ambient fill (:1586); play shots match |
| 8 | Warden from the four Adventurer parts on one skeleton, animated together | met | main.c:1620-1625 four Adventurer parts each given Animations.glb, played together (warden_play :253); play shots show a whole, coherent body |
| 9 | Moving: WASD, arrows, stick; 5 m/s per dt; no faster diagonally; faces movement | met | main.c:1136-1144 keys and left stick; :1045-1056 clamped to length 1, speed*dt, face_goal from direction; move.png: she moved right and faces right |
| 10 | Touch stick where a finger lands off buttons, stops on lift | met | main.c:1156-1184 stick origin at the press off the buttons, released on up; drawn at :1261-1264 |
| 11 | Touch pause top right, switch bottom right with both weapons; neither moves her; menus tapped | met | pause_rect/switch_rect (:1093-1105), checked before the stick (:1160-1161); switch drawn only with the gun (:1256); menus are wgf_ui widgets |
| 12 | Animations: Idle, Run, attack, HitRecieve, Death | met | main.c:65-67 and warden_animate (:292-308); title.png idle, move.png running with sword raised |
| 13 | Attack from the waist up while moving, legs running on | met | main.c:269 layer from "Abdomen" while moving (:298); move.png legs mid-stride, sword arm raised |
| 14 | Changes blend over 0.2 seconds | wrong | warden base changes fade 0.2 (:302-306), but the upper-body attack layer fades in and out over 0.1 (:269, :276), and enemies' HitRecieve/Death over 0.1 (:457, :466) |
| 15 | Materials as authored, metallic and roughness honoured | met | warden parts keep their glTF materials; enemy material reads base_color, roughness, metallic from each source (:361-368) and uses them in enemy.glsl |
| 16 | Weapon in her right hand, following it | met | Sword.glb/Gun.glb given the same clips (:1626-1631); move.png and pause.png show the sword in her hand mid-animation |
| 17 | Sword: 0.8 s, 2 m, 120 degree arc, 10 damage | met | main.c:864-881 cooldown 0.8*mult, reach 2 (:613), cos >= 0.5 arc, damage 10 (:612) |
| 18 | Gun: 0.5 s, nearest in 12 m and 90 degrees, glowing sphere at 20 m/s, first hit, 6 damage | met | main.c:886-969: 12 m, cos >= 0.7071, 0.5 s, emissive sphere (:1659-1662), 20 m/s, breaks on first hit for 6 |
| 19 | Both weapons: last picked held; Q or shoulder switches | met | Gun card sets held to gun (:715); Q (:1432) and either bumper (:1145-1147) switch |
| 20 | Health 100, bar above head facing camera | met | play.png/move.png: green bar above her head, drawn screen-facing from her projected head point (:1268-1276); max_hp 100 (:608) |
| 21 | Enemies: other outfits' parts, tinted red, running | wrong | play.png, move.png, pause.png: the red enemies lie on their sides along the ground, run pose seen side-on from above and longer than the warden (move.png lower right), not standing; parts from the nine other outfits (:1608-1612) |
| 22 | Spawn at edge, out of view where possible; 2.5 m/s at her; pushing apart | met | pick_spawn (:487-503) edge points tried 16 times for out of view; 2.5 m/s (:788); grid separation (:793-822); crowd.png ring of enemies around her |
| 23 | Contact 8/s; health 20 +5/min; HitRecieve and Death; sinking | met | :830 8*dt; enemy_hp_now (:335); hit/death clips (:457, :466); sink and free (:848-851) |
| 24 | Waves: 5, +10 every 30 s, up to 200 | met | cap_now (:541-548): 5 + 10*floor(t/30), capped at 200 |
| 25 | Gems: dropped on kill, small green spinning; drawn within 3 m; 1 xp | met | gem_drop on kill (:458); green low-poly sphere (:1653-1658) spun (:997); pull 3 m (:975); xp++ (:990). None caught in the shots |
| 26 | Death bursts: 40 red sparks, flying and falling, additive, 0.6 s fade; 2,000 | met | main.c:1664-1673 max 2000, life 0.6, gravity, red fading to 0 alpha, ADD; burst 40 (:461). None caught in the shots |
| 27 | Target ring: thin, sword's reach, pulsing 1/s, own shader on ground coords | met | ring.glsl: distance of wgf_world_pos.xz from center, radius = reach (:1447), sin(time*2pi); play.png thin cyan ring about 2 m |
| 28 | Spawn warnings: red circle filling over 1 s, own shader, fill passed in | met | warning.glsl fill from wgf_instance_value; set to w->t over 1 s (:1013), enemy at 1 s (:1008-1011); none in the shots |
| 29 | Hit flash: white 0.1 s, still animating, own shader on lit enemy | met | instance value 1 for 0.1 s (:463-465, :837-839) while HitRecieve plays; enemy.glsl lights then mixes toward white |
| 30 | Experience bar along the top; level 2 at 5, each 5 more | met | play-later.png bar 40% at 2 kills; xp_need = 5*level (:666) |
| 31 | Level up: play stops, three cards with name, icon, text; click/tap/arrows+Enter/pad | met | state S_LEVELUP stops tick (:1035); three wgf_ui_tile with icon view and text (:1367-1374), focus on card0; no shot shows one |
| 32 | The cards as given | met | make_cards/apply_card (:683-717): +5 damage, *0.85 time, +0.5 reach, Gun only without it, More bullets one more target |
| 33 | Gear: random part of another outfit, swapped at once, in step, bonus | met | outfit differs from the slot's (:690-693); equip and sync_animation (:313-324, :286-290); +10 hp, armor 10%, +0.5 m/s, +1 m pull (:720-729) |
| 34 | Cards and buttons from panel.png and button.png nine-slices | met | title.png Play/Quit and late.png panel and buttons in the UI art, corners crisp; skins with borders at :1291-1300 |
| 35 | HUD: xp bar and level, time, defeated and fps, gear and weapon icons; none turns | met | play.png: level 1 and bar top, 0:02 top left, Defeated and fps top right, four gear and two weapon icons at the bottom, all screen-space |
| 36 | Sound: five effects, music looping and ducked to half when paused, volume | met | slash/shot/hit/gem/level played (:868, :912, :834, :991, :741); music looped on the music bus, bus at 0.5 when paused (:583); master volume from the slider (:1349) |
| 37 | --enemies=N and --seed=N; same seed same enemies | met | main.c:1556-1562 options; seeded generator drives spawn places and outfits (:404, :493-494); crowd.png run held 200 |

met 34, wrong 3, missing 0, can't tell 0
