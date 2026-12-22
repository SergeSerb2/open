# Five worlds for Open

Pick one. The world you pick carries the setup, the landing page, the stills, the film and the look of the browser.

| # | World | The sentence | Dare |
|---|---|---|---|
| 1 | **Elsewhere** | Every Space is a door in the middle of nowhere, and behind each one it is a different time of day. | Safe to love. It grows from today's doorway-and-sun mark. |
| 2 | **Your Tune** | Your pinned tabs are the pins of a music box, so your browser plays a tune that no one else has. | Unusual. It needs sound to be complete. |
| 3 | **Lift** | You set up the browser inside a hot-air balloon while it fills, and each stripe is one of your Spaces. | Warm and easy. |
| 4 | **Sunny Side** | You crack an egg: the yolk is the sun, and the white sets into your browser window. | I would not show this one to a careful client. |
| 5 | **The Mess** | Your mess of tabs, lit from the right side, casts the shadow of a calm browser. | I would not show this one to a careful client. |

How to look at them: open `sheet.png` first. Then play the five videos. Then read the world that you like.

## Rules that all five worlds share

These rules are the plan. None of this is in the browser yet.

**The seven steps.** 1 bring your tabs, 2 colors, 3 search, 4 block ads, 5 essentials, 6 default browser, 7 finish. The order is the same in each world.

**Skip.** The step name and "Skip setup esc" stay on the screen from the first second. Esc goes to the finished window in less than one second. A skipped step keeps its safe default.

**Keyboard and screen reader.** Each 3D action has a real control behind it, not a picture of one. Tab moves between controls. Arrow keys change a value. Enter confirms. The screen reader reads the plain question first ("Choose the colors of your first Space"), then the options. The 3D scene is marked as decoration. Drag actions always have a key: hold Space or press Enter.

**No cut.** The last frame of the setup and the first frame of the browser are the same frame. The final scene must use the true layout of the app window. My pictures use a layout that I drew for them (sidebar 285 pt, page inset 9 pt). I did not measure it in the app. At the end, the camera is square to the window, the 3D material fades from the interface in 300 ms, and the live window is already in its place below.

**Your data stays on the computer.** Tab titles and icons go into the scene as local textures. Nothing is sent out.

**True numbers only.** The scene shows a number only if the browser can count it, for example the imported tabs. The tracker numbers in the stories below need a check of the tab addresses against the block list. If we do not build that check, the scene shows no number.

**Wow first, then calm.** Setup, site and film use the full world. In daily use, only color, material, icons and quiet motion stay. No daily motion is longer than 400 ms, and none repeats without an action from you.

**Reduced motion.** The person sees seven still pictures with 150 ms cross-fades. No camera moves.

**Weak GPU.** The app measures 30 frames at the start. If the scene misses its budget, the app uses the same seven stills. The setup is never slower than a normal form.

**Landing page.** It starts as a private preview: one link, one shared password, `noindex`, no analytics from other companies. Nothing on it says that Open is public.

**Film.** 60 to 90 seconds, 4K, music, sound design and short text on the screen. No voice.

---

## 1 Elsewhere

*Every Space is a door in the middle of nowhere, and behind each one it is a different time of day.*

Files: `1-elsewhere-signature.png`, `1-elsewhere-arrival.png`, `1-elsewhere.mp4`

### Setup, 62 seconds

| Time | Step | What you do | What is yours |
|---|---|---|---|
| 0-7 s | Start | Blue dusk on a flat salt lake. One closed door stands alone. You hear wind. You push the door. | Nothing yet. That is the point. |
| 7-17 s | 1 Tabs | You carry your things through. Each old tab is a small object on the salt. Hold Enter, and they slide over the doorstep in a line. | The objects have your site icons. The number in the salt counts your tabs. |
| 17-29 s | 2 Colors | The salt asks "Which weather is yours?" More doors open: noon wheat, snow, red desert, green sea, night rain. You stop in front of one. Its light falls on you. | The door leaf takes your color. The ground takes its reflection. |
| 29-35 s | 3 Search | A signpost with one arm for each search engine. You turn it to the arm that you trust. | The arm shows your choice. |
| 35-42 s | 4 Block ads | Behind one door is a loud street with signs. You shut the door. The noise stops at once. | The street shows the number of trackers in your imported tabs. |
| 42-51 s | 5 Essentials | You choose what you keep in your pockets: up to eight objects. They hang on hooks on the door leaf. | Your eight sites. |
| 51-55 s | 6 Default | You move the house number onto this door. It is now your front door. | Your first name, if you typed one. |
| 55-62 s | 7 Finish | You walk through the door. It becomes wider while you walk. | See below. |

**Arrival.** The doorway grows until it has the shape of a page. The door leaf turns flat beside it and becomes the sidebar. The hooks become the essentials. The weather behind the door becomes the picture on the first page. The brass knob rolls to the sidebar edge: later it is the handle that hides the sidebar.

### Landing page

You see one closed door on the salt. The page has no menu at first. Scroll opens the door, and the light runs down the page and shows the headline. Each part of the page is one door with its own weather. Split View is two doors side by side. Peek is a door that is open by a hand's width. Agents are a door with a lamp on, and somebody is at work behind it. At the end, your local time sets the sky.

### Film

1. A row of thirty doors at dusk. They open one after the other, and each one throws a different time of day on the salt.
2. The camera goes through a snow door and comes out in wheat, without a cut.
3. A person sits on a chair in the light of a door and reads. The camera moves back, and the light is a browser window.

Text: "You were never in one place." / "So have more than one door." / "Open."
Music: one bowed double bass and wind, then a slow brass chord for each door that opens.

### Daily use

- A new Space opens as a door for 350 ms. Its light moves over the sidebar one time.
- The page edge has a soft light from the Space color, as if the sun is behind the page.
- At night the light is lower. A Space that an agent uses has a small lamp at its name.

### Mark

The doorway is now a closed ring, so it is an O. The sun is inside it, up and to the right.
**512:** cream ring, sky, wheat, sun, open leaf, light on the ground. **64:** ring, sky, wheat, sun. **16:** ring and sun only.
**In the scene:** it is the door itself. **Weak point:** at 16 px, the tall ring can look like a zero. I made it wider for this reason.

### Cost

| | |
|---|---|
| How | Live 3D. The room behind a door is a second small scene, seen through a mask. The salt light is baked. |
| Measured | The test scene has 5.3 million triangles, most of them wheat and snow. That is too much for live use. Cards and instances must bring it below 300 000. |
| GPU, M1, 120 Hz | 5 to 7 ms of the 8.3 ms per frame at 1.5x scale. **Guess.** |
| Download | 14 to 18 MB. **Guess.** Most of it is sky and salt textures. |
| Risk | Medium. Wet reflections and wheat are the hard parts. If they look cheap, the world dies. |

**Strongest point:** it explains Spaces without a word. **Weakest point:** a door in an empty landscape is a known surreal picture. The weather, the salt question and the window at the end must make it ours.

**Versions: signature 7, arrival 5.** Early versions had burnt light and text that nobody could read. The sun was pale, light came out behind the doors, and the headline stood on top of the tree. All are corrected.

---

## 2 Your Tune

*Your pinned tabs are the pins of a music box, so your browser plays a tune that no one else has.*

Files: `2-your-tune-signature.png`, `2-your-tune-arrival.png`, `2-your-tune.mp4` (with sound)

### Setup, 58 seconds

| Time | Step | What you do | What is yours |
|---|---|---|---|
| 0-6 s | Start | A white enamel plate. A smooth red cylinder without pins. It turns, and it makes no sound. | Nothing yet. |
| 6-18 s | 1 Tabs | Each tab goes into the cylinder as a brass pin, tap, tap, tap. You hold Enter, and your tabs go in as fast as a drum roll. | Your site names are engraved on the steel teeth. The site address sets the pitch, so your tabs make your tune. |
| 18-26 s | 2 Colors | You dip the cylinder in lacquer. | Your color, wet, with a real reflection. |
| 26-31 s | 3 Search | Four keys hang on hooks, one for each search engine. You take one. | The form of the key. |
| 31-38 s | 4 Block ads | The tune has sour notes. You pull those pins out. The tune becomes clean. | The pins are the trackers in your imported tabs. You hear the difference. |
| 38-46 s | 5 Essentials | You set up to eight jewels in the end cap. A jewel is a bearing: the parts that move most sit in it. | Your eight sites, each with a note. |
| 46-51 s | 6 Default | You put the key in and turn it. | The spring holds one more turn for each day of the week. |
| 51-58 s | 7 Finish | You release the stop lever. The tune plays in full for the first time. | See below. |

**Arrival.** The camera moves back while the tune plays. The steel teeth become wider and are the rows of the sidebar. The cylinder unrolls to the right like a sheet, and the sheet is the page. The last note is the sound of a new tab.

**One true detail.** In a real music box, the cylinder moves sideways by a hair, and the same comb plays another tune. That is what a Space does. Change the Space, and the same browser plays another tune.

### Landing page

The page is silent until you press a key. A long cylinder turns with your scroll, and each feature is a row of pins. The three-note phrase for Split View is two tones together. Peek is one soft tone. You can type your name: the cylinder gets pins for it and plays it. You can send that tune to a friend.

### Film

1. Macro: one pin lifts one steel tooth, the tooth bends, and lets go. The first sound of the film.
2. A field of brass pins goes past like a city at night, and the tune builds.
3. The cylinder shifts by a hair. All lights change color, and the same pins play a different song.

Text: "You open the same things every day." / "Listen." / "Open."
Music: one steel comb, and the full tune arrives only at 0:50 with strings below it.

### Daily use

- The selected tab goes down by 1 pt and comes back, like a tooth.
- A pin that you add gets a quiet tick. Sound is off by default, and one switch turns it on.
- Essentials have a jewel highlight that follows the pointer.

### Mark

You look at the end of the cylinder. The round end is the O, the comb comes in from the left, and the cut amber jewel is the sun.
**512:** ring with seven comb cuts and six pins. **64:** four cuts, no pins. **16:** a closed ring, two short cuts, the jewel.
**In the scene:** it is the end of the cylinder, with a brass ring and the jewel. The first version had a white ring and a round jewel, and it looked like the egg of world 4. **Weak point:** the cuts can look like speed lines.

### Cost

| | |
|---|---|
| How | Live 3D and live sound. The same score moves the pins, bends the teeth and makes the tones. The video uses this method already. |
| Measured | 240 000 triangles, 723 objects. The sound comes from 60 lines of code, no samples. |
| GPU, M1, 120 Hz | 4 to 5 ms per frame without true lens blur. **Guess.** |
| Download | 5 to 8 MB. **Guess.** |
| Risk | Low to medium. Clean reflections on metal need good baked light. |

**Strongest point:** it is truly personal, because two people never hear the same tune. **Weakest point:** many people start a new browser with the sound off. The teeth and pins must be enough without sound.

**Versions: signature 8, arrival 3.** The steel was green, the end cap was not visible, and the type on the plate was cut. The end cap then looked like an egg, so it is now brass with a cut jewel. The scroll had a white back.

---

## 3 Lift

*You set up the browser inside a hot-air balloon while it fills, and each stripe is one of your Spaces.*

Files: `3-lift-signature.png`, `3-lift-arrival.png`, `3-lift.mp4`

### Setup, 55 seconds

| Time | Step | What you do | What is yours |
|---|---|---|---|
| 0-6 s | Start | You stand in a tunnel of loose cloth on wet grass at 6 in the morning. A fan starts. The cloth lifts from your face. | The word "Hello" is sewn into the cloth. |
| 6-16 s | 1 Tabs | Your tabs come in as patches. A sewing line runs along each one. | Each patch has a site icon. |
| 16-26 s | 2 Colors | You run your hand along the stripes. The sun behind the cloth shows the true color. You pick yours. | The stripes are your Spaces. The color of the light in the full room changes. |
| 26-31 s | 3 Search | You light the pilot flame. The valve has one position for each search engine. | Your choice. |
| 31-37 s | 4 Block ads | You cut the sandbags. Each one is one kind of tracker. The floor moves. | The number of bags is from your imported tabs. |
| 37-44 s | 5 Essentials | You put up to eight things in the basket. | Your eight sites. |
| 44-48 s | 6 Default | You untie the last rope. | |
| 48-55 s | 7 Finish | You pull the burner. Two seconds of flame, and the ground goes away. | |

**Arrival.** You come out above the clouds. The balloon does not carry a basket. It carries a large sail, and the sail is your browser window: the sidebar is the first panel of cloth, the page is the second one. The wind drops, the cloth becomes flat, and the window is real.

### Landing page

The page starts inside the closed cloth, almost dark. Scroll is the burner: each scroll fills the balloon more, and it gets lighter. At the first feature you are in the air. The features are other balloons at different heights. When you stop, everything moves slowly in the wind.

### Film

1. Inside: the cloth fills, and a shadow of another balloon goes across the stripes.
2. From below: forty balloons leave the fog, each with the colors of a different person.
3. A silent sail with a browser window on it, high above the clouds, with only the sound of rope.

Text: "Most browsers sit on you." / "This one lifts." / "Open."
Music: a small brass band that warms up out of tune and is in tune at the moment of lift-off.

### Daily use

- The sidebar has a very fine cloth weave and one seam line between pinned and today tabs.
- When you change the Space, the color moves over the sidebar like light through cloth, 300 ms.
- A finished download lifts by 4 pt and settles.

### Mark

You stand below the balloon and look up. The round body is the O, the mouth is the opening, and the flame is the sun.
**512:** twelve bent stripes in three warm colors. **64:** eight stripes. **16:** a ring with two soft color changes, the dark mouth, the sun.
**In the scene:** it is the balloon itself. I moved away from a full color wheel, because it looks like the wait cursor of a Mac, and from straight rays, because they look like a flag. **Weak point:** it is the busiest of the five at 64 px.

### Cost

| | |
|---|---|
| How | Live 3D. One cloth surface moves with a sum of waves, which is cheap on a GPU. Clouds are a baked picture. |
| Measured | 224 000 triangles, 21 objects. This is the smallest scene to run live. |
| GPU, M1, 120 Hz | 3 to 4 ms per frame. **Guess.** |
| Download | 4 to 6 MB. **Guess.** |
| Risk | Low. The danger is taste, not technique. |

**Strongest point:** the feeling. Your colors become the light in the room. **Weakest point:** balloons are a common picture for "freedom", and this is the least surprising world of the five.

**Versions: signature 7, arrival 9.** The cloth was milky, then too shiny. The letters were too narrow. The clouds looked like mountains with snow until I built them from round domes. The far balloons had no ropes.

---

## 4 Sunny Side

*You crack an egg: the yolk is the sun, and the white sets into your browser window.*

Files: `4-sunny-side-signature.png`, `4-sunny-side-arrival.png`, `4-sunny-side.mp4`

### Setup, 50 seconds

| Time | Step | What you do | What is yours |
|---|---|---|---|
| 0-5 s | Start | Morning sun on green tiles. An empty blue pan. A carton of eggs. A fly crosses the picture and is gone. | |
| 5-14 s | 1 Tabs | A loaf arrives. Your tabs are toast fingers: chop, chop, chop. They fall in a row on the left. | Each toast has a site name, burnt in. |
| 14-24 s | 2 Colors | You choose an egg. You hit it on the edge of the pan. Time slows down twenty times. | The shell has your color. Each egg in the carton is a Space. |
| 24-29 s | 3 Search | You turn the knob of the stove. It has one stop for each search engine. | Your choice. |
| 29-35 s | 4 Block ads | Three pieces of shell are in the white. You take them out. Everybody knows how good this feels. | The number of pieces is from your imported tabs. |
| 35-42 s | 5 Essentials | Salt, pepper, jam, one small tomato: up to eight small dishes at the top. | Your eight sites. |
| 42-45 s | 6 Default | You put your fork beside the pan. This is your place at the table now. | |
| 45-50 s | 7 Finish | The camera goes straight up. The white runs into the corners of the square pan and sets. | |

**Arrival.** From above, the pan has the exact form of the window. The cooked white is the page, with the text pressed into it. The toast is the list of tabs, and the open tab is the one with butter. The yolk goes to the corner of the page and stays there as the sun. The enamel becomes the sidebar.

### Landing page

One egg in the center, very large, in full sun. You click it. It breaks, and the page sets from the middle to the edges, with each letter in its place. Each feature is a dish from the same kitchen: Split View is an egg with two yolks. Peek is a soft egg with the top cut off. Folders are a sandwich. Agents are the cook behind the door: you see only the hands. The tone is dry and short, never cute.

### Film

1. The crack at one thousand frames per second: shell, thread of white, a perfect yolk, and no sound at all.
2. A table for forty people from above. Each pan is a different browser window.
3. A fork comes in, stops above the yolk, and the screen goes to black. Then the sound of the bite.

Text: "Good morning." / "This is a browser." / "Open. Eat something."
Music: one dry 1960s bossa guitar with kitchen sounds as the drums.

### Daily use

- The selected tab has a warm butter color.
- The loading line is a drop of yolk that runs along the top edge.
- An empty window shows one clean pan and nothing else.

### Mark

The white is the O. The yolk is the opening and the sun. The white is a soft square, because it set in a square pan, so the mark is also a window.
**512:** soft square, yolk, highlight. **64:** the same with fewer curves. **16:** a white ring on blue with an orange center.
**In the scene:** it is the egg in the pan. **Weak point:** at 512 px it is an egg before it is an O. At 16 px it is the clearest O of the five.

### Cost

| | |
|---|---|
| How | Mixed. The crack and the flow are baked as mesh frames. The shell color, toast and page are live. |
| Measured | 187 000 triangles, 68 objects. The clear white needs refraction, and that is the cost. |
| GPU, M1, 120 Hz | 5 to 6 ms per frame while the raw white is on the screen, 2 to 3 ms after it sets. **Guess.** |
| Download | 12 to 20 MB. **Guess.** The baked flow is the large part. |
| Risk | High. Food that is almost right looks bad. My raw white is good, not perfect, and a final version needs a real fluid simulation. |

**Strongest point:** nobody has seen a browser do this, and people will tell a friend. **Weakest point:** it is a joke first and a product second. Some people do not eat eggs, and some will find it silly.

**Versions: signature 6, arrival 7.** The yolk was black, then salmon. The toast looked like wood. The handle did not touch the pan. In the first video nothing happened in the second half.

---

## 5 The Mess

*Your mess of tabs, lit from the right side, casts the shadow of a calm browser.*

Files: `5-the-mess-signature.png`, `5-the-mess-arrival.png`, `5-the-mess.mp4`

### Setup, 66 seconds

| Time | Step | What you do | What is yours |
|---|---|---|---|
| 0-6 s | Start | A black screen. One lamp cord. You pull it. A cone of light, a bare wall, dust. | |
| 6-24 s | 1 Tabs | Your tabs fall into the room: crumpled paper, boxes, old disks, a wet newspaper. It is a lot, and it is a little embarrassing. Some pieces hang on threads. You turn them. The shadow on the wall is chaos, then for one moment it is a window. You turn back. Click. | The text on the wall gives your true number: "214 tabs. Turn the mess until it is quiet." |
| 24-33 s | 2 Colors | You push a colored sheet into the lamp holder. The shadow of the sidebar fills with color. | Your color, as light on a wall. |
| 33-38 s | 3 Search | You turn the focus ring. The shadow of the address bar becomes sharp. | The ring has one stop for each search engine. |
| 38-45 s | 4 Block ads | Some pieces throw ugly shadows over the page. You pick them out of the air. | The pieces are the trackers in your imported tabs. |
| 45-53 s | 5 Essentials | You hang up to eight small objects. Each one throws a clean icon on the wall. | Your eight sites. |
| 53-57 s | 6 Default | You tighten the screw of the turntable. Now it always stops here. | |
| 57-66 s | 7 Finish | All threads go at once. The mess falls to the floor. The shadow does not move. | |

**Arrival.** Nothing hangs in front of the wall, but the window is still there. The camera moves square to the wall. The shadow lines fill with real text and color, and the lamp dims to normal screen light. This is the only world in which the arrival is the idea itself: you never see the browser come in, because it was the shadow all the time.

### Landing page

The page is a wall in the dark, and your pointer is the lamp. In front of it hangs a heap that you cannot read. When you scroll, the heap turns. At each feature, the shadow becomes a clear picture: a split window, a small Peek, a folder. For agents, it is two hands at work. The headline is also a shadow. It becomes sharp only when you are at the right place.

### Film

1. A heap of junk turns in the light. The shadow is noise, noise, noise, and then it is a perfect window for eight frames.
2. All threads are cut. The mess falls in slow motion past a shadow that does not move.
3. A person walks through the light with a cup of tea. The shadow of the person sits down inside the window.

Text: "Yes, we saw your tabs." / "Nothing is on fire." / "Open."
Music: objects from the heap are the drums, loose at first, and all of them hit the same beat when the shadow is complete.

### Daily use

- Panels have a true soft shadow from one lamp, at the top left, at the same angle everywhere.
- When tabs move to the archive at night, their shadows get soft and then they are gone.
- The Library shows old tabs as a neat pile. You can take one out.

### Mark

A black O that is a shadow, with a bright center. The center is the lamp and the sun.
**512:** the O is made of sixteen pieces that do not fit well, with four in color, on threads. **64:** a clean O with one red piece. **16:** a clean black O with an amber center.
**In the scene:** loose pieces hang in the light, and together they throw a perfect O on the wall. A roll of tape does the same in the top right of the signature frame. **Weak point:** at 64 px it is close to a target.

### Cost

| | |
|---|---|
| How | Live 3D with one lamp and one sharp shadow map. The fall of the heap is baked (one file of 44 KB in the test). The shadow is exact, because each piece is built along the light rays. |
| Measured | 492 000 triangles, 1056 objects. One light only. |
| GPU, M1, 120 Hz | 4 to 6 ms per frame. **Guess.** The light cone can use a simple shader. |
| Download | 8 to 12 MB. **Guess.** |
| Risk | Medium. The shadow edge must stay sharp at 4K. The answer is to draw the last shadow as vectors, not as a map. |

**Strongest point:** it is the true story of the product in one picture, and everybody has this problem. **Weakest point:** it starts dark and with a little guilt. The humor must be kind. Also, shadow sculpture is a known art form. This scene copies no work, but people will name earlier artists.

**Versions: signature 4, arrival 5.** The heap was thin, then too much like paper flowers. The lamp blocked the view, the window was cut, and the picture on the page was an empty black box.

---

## My ranking

1. **The Mess.** It is the only idea that says why the product exists. The arrival without a cut is not a trick here, it is the meaning. The film almost writes itself. It is also the frame that a stranger will ask about.
2. **Elsewhere.** It is the most beautiful one and the best system: one door for each Space gives us years of new weather, and it keeps the mark that we have. It loses because a door in a landscape is less new.
3. **Your Tune.** It has the best detail and the best daily use, and it is the most personal one. It loses because half of it is sound.
4. **Sunny Side.** It has the best small mark and the most courage. It loses because the joke is strong on the first day and weaker on day thirty.
5. **Lift.** It is the cheapest and the safest, with a very good feeling inside the cloth. It loses because other companies have used balloons for the same promise.

If you want the safest choice that is still a "wow", take Elsewhere. If you want people to talk about it, take The Mess.

## Money, time and proof

| Fact | Value | Status |
|---|---|---|
| Final still, 2560x1440 | 1.5 to 4.6 minutes for each frame. The signature of Lift is the exception: 11.6 minutes. The average is 3.7 minutes. | Measured on the M1 GPU, at low priority beside other work |
| Video test, 1280x720 | 17 to 25 seconds for each frame in worlds 1, 2 and 4, about 45 in world 5, about 60 in world 3 | Measured on cloud computers with 8 CPU cores |
| Video files, 6 seconds, 30 frames per second | 1.8 to 6.0 MB for each world | Measured |
| 4K film of 75 seconds, 24 frames per second | About 250 hours on one M1 at still quality. Lift needs up to three times more. With a quarter of the samples: about 70 hours. | Calculated from the still times. The 70 hours are a **guess**. |
| GPU load and download of the live version | The numbers in each world | **Guess.** No live version exists. The first task after the choice is a live test of the signature scene on the M1. |
| Marks readable at 16 px | All five are closed rings at 16 px and after a blur | I checked the pixels myself. No other person was asked. |

The setup actions, the site, the daily use and the rest of the film are text only. The stills and the 6-second videos are the only parts that exist as pictures.

The browser windows in the arrival frames are pictures of a planned design, with invented sites and tabs. They are not screenshots of the app.

## Sources

- **Models, scenes, textures:** all made for this task with Python scripts in `brand/concepts/`. No model, texture, photo or light map from another source.
- **Sound:** the tune and the steel tones are made by `2-your-tune/tune.py`. The melody is original.
- **Fonts, all SIL Open Font License, from the Google Fonts repository:** Instrument Sans, Gloock, Caprasimo, Dela Gothic One, Barlow Semi Condensed, Big Shoulders Stencil, Saira Stencil One, Newsreader. They are not in the repository.
- **Tools:** Blender 5.2.6 with Cycles and Open Image Denoise, ffmpeg, headless Chrome for the flat interface pictures and the marks.
