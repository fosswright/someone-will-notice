# Someone Will Notice -- text content

Source for the game's C string table. Everything in a quoted `"..."` line
below is meant to appear on screen and must obey the bitmap font's hard
limits. Everything else on this page (headings, notes, this guide) is for
humans and is not checked.

**Machine-checkable format.** Every line meant for the string table looks
like:

    `[TYPE] "TEXT"`
    `[TYPE:ID] "TEXT"`

`tools/checktext.py` parses every such line in this file and validates it.
`{NAME}`, `{LEADER}` and `{N}` are runtime placeholders, not literal text --
the braces are not in the allowed character set on purpose, and the checker
treats those three tokens as the one exception: it strips them before the
character-set check and substitutes worst-case text (`{NAME}`/`{LEADER}` ->
7 letters, `{N}` -> 3 digits) before the length check, so a line that only
just fits with a long name still fails loudly instead of clipping on device.

Where a shout line names two colonists (a witness and the one the shout is
about), the template carries `{NAME}` twice. The engine fills the first
occurrence with the witness (who the arrow points at) and the second with
the subject, in that order.

## Voice guide

- **Spare.** Short, declarative. Let the fact carry the weight; don't add an
  adjective to do the job a plain noun already does.
- **Dry.** Understatement over emphasis. A colonist who just watched someone
  drown does not narrate their feelings about it.
- **Humane.** These are people, not resources. Grief, relief, and stubbornness
  get a line each, never a speech.
- **Defiant, not triumphant.** Chins up without pretending the water isn't
  real. Nobody here is having a good time and nobody says so either.
- **Never explain the mechanism.** No sender, no world name, no ship, no
  device, no "they." How they arrived is not a gap to be filled in later --
  it's decided, and the decision is silence.

---

## 1. Title

The name alone. There was a line under it once; it answered the name before
anybody had wondered.

---

## 2. Waking card

First thing the player reads on NEW.

Main:

[CARD:WAKING_A] "YOU ARE {LEADER}."
[CARD:WAKING_A] "YOU WOKE ON COLD SAND."
[CARD:WAKING_A] "YOU DON'T REMEMBER THE TRIP."
[CARD:WAKING_A] "NOBODY SENT HERE HAS COME BACK."
[CARD:WAKING_A] "TWO OTHERS WOKE HERE TOO. FIND THEM."
[CARD:WAKING_A] "WATCH HOW FAR THE SEA COMES IN."

Alternate 1:

[CARD:WAKING_B] "YOU ARE {LEADER}."
[CARD:WAKING_B] "YOU WOKE. THE SAND WAS COLD."
[CARD:WAKING_B] "NOBODY SENT HERE HAS COME BACK."
[CARD:WAKING_B] "TWO OTHERS WOKE HERE TOO. FIND THEM."
[CARD:WAKING_B] "WATCH HOW FAR THE SEA COMES IN."

Alternate 2:

[CARD:WAKING_C] "YOU ARE {LEADER}."
[CARD:WAKING_C] "YOU WOKE WITH NOTHING."
[CARD:WAKING_C] "TWO OTHERS WOKE HERE TOO. FIND THEM."
[CARD:WAKING_C] "WATCH HOW FAR THE SEA COMES IN."

---

## 3. Rally

What a stranger says when the leader reaches them (press A).

[MSG] "{NAME}: YOU TOO. NOT DEAD YET, THEN."
[MSG] "{NAME}: I THOUGHT I WAS ALONE."
[MSG] "{NAME}: SO IT WASN'T JUST ME."
[MSG] "{NAME}: ANOTHER FACE. GOOD."
[MSG] "{NAME}: I DON'T REMEMBER ARRIVING."
[MSG] "{NAME}: GOOD. I WAS GETTING WORRIED."
[MSG] "{NAME}: HOW LONG HAVE YOU BEEN HERE?"

### Keeps at your side

After the stranger's words, once they clear, when the newcomer has no order
and no fire burns: it will follow the leader until he gives it work, a role
or EXPLORE. One line, every such rally. Said too the first time a colonist
with no order starts following outside the rally (the fire went out, its
role was taken off), once in each spell without an order.

[MSG] "{NAME} FOLLOWS YOU."

Chronicle line recorded for a rally:

[CHRON:RALLIED] "{NAME} JOINED {LEADER}."

---

## 4. Shouts

The alert system. A colonist calls out and is heard within earshot -- 24
tiles, which is 48 m, and measured rather than picked. Each line is spoken and carries the speaker's name at the
front, so 38 chars covers the whole line.

**The shouts that are about somebody's life -- cut off, the way home
going under, and the two deaths -- do NOT reach the player through the
leader's ears. They reach him only if another living colonist was near enough
to hear and passed the news on, and a lone colonist who shouts is never heard
at all. So those shouts come in two forms: the first-person line the leader
heard for himself, and a passed-along line in the voice of whoever heard it.
The passed-along lines carry `{NAME}` twice -- the hearer first, the one in
trouble second.**

### Water rising at my feet

[MSG] "{NAME}: WATER AT MY FEET!"
[MSG] "{NAME}: IT'S RISING FAST HERE!"
[MSG] "{NAME}: MY FEET ARE WET ALREADY!"
[MSG] "{NAME}: THE SEA'S COMING IN HERE!"
[MSG] "{NAME}: GETTING WET OVER HERE!"

### I'm cut off / trapped (critical -- pause and pan)

[MSG] "{NAME}: I'M CUT OFF!"
[MSG] "{NAME}: CAN'T GET THROUGH, HELP!"
[MSG] "{NAME}: TRAPPED! WATER ALL AROUND!"
[MSG] "{NAME}: I'M STUCK, THE PATH'S GONE!"
[MSG] "{NAME}: NO WAY BACK FROM HERE!"

### Cut off, passed along (nobody near the leader; a colonist heard it)

Somebody else was near enough to hear the shout and brought the news back.
The arrow points at the one who is trapped, not at the one speaking.

[MSG] "{NAME}: {NAME} IS CUT OFF!"
[MSG] "{NAME}: {NAME} CAN'T GET BACK!"
[MSG] "{NAME}: I HEARD {NAME} SHOUTING!"
[MSG] "{NAME}: {NAME}'S TRAPPED OUT THERE!"

### {NAME} drowned (heard by neighbours, passed along; critical)

[MSG] "{NAME}: {NAME} IS GONE."
[MSG] "{NAME}: {NAME} DIDN'T COME UP."
[MSG] "{NAME}: {NAME} WENT UNDER."
[MSG] "{NAME}: WE LOST {NAME}."
[MSG] "{NAME}: {NAME} DROWNED. I SAW IT."

### Stockpile full

[MSG] "{NAME}: STOCKPILE IS FULL."
[MSG] "{NAME}: NO MORE ROOM IN THE PILE."
[MSG] "{NAME}: WE'RE OUT OF SPACE HERE."
[MSG] "{NAME}: PILE'S FULL, NEED MORE ROOM."

### Camp finished

[MSG] "{NAME}: THE CAMP STANDS!"
[MSG] "{NAME}: IT'S DONE. WE HAVE A CAMP!"
[MSG] "{NAME}: THE CAMP IS FINISHED!"

### Tide turning (falling now)

[MSG] "{NAME}: THE TIDE'S TURNING!"
[MSG] "{NAME}: IT'S FALLING NOW!"
[MSG] "{NAME}: THE WATER'S GOING BACK OUT!"
[MSG] "{NAME}: TIDE'S ON ITS WAY OUT!"

### High ground reached (after the bell)

[MSG] "{NAME}: MADE IT TO HIGH GROUND!"
[MSG] "{NAME}: I'M SAFE UP HERE!"
[MSG] "{NAME}: HIGH GROUND. MADE IT!"
[MSG] "{NAME}: CLEAR OF THE WATER NOW!"

### The flats are out (the ebb gives the clay beds back)

[MSG] "{NAME}: THE FLATS ARE OUT!"
[MSG] "{NAME}: THE WATER'S OFF THE FLATS!"
[MSG] "{NAME}: LOW WATER. THE CLAY'S BARE!"

### Found someone (a colonist sees a stranger nobody has found)

[MSG] "{NAME}: SOMEONE'S OUT HERE!"
[MSG] "{NAME}: ANOTHER ONE, OVER HERE!"
[MSG] "{NAME}: I SEE SOMEONE. OVER THERE!"

### Need more wood (the camp waits on wood and none is marked to chop)

[MSG] "{NAME}: WE NEED MORE WOOD."

### The fire's getting low (the hearth is under five wood and none is coming)

[MSG] "{NAME}: THE FIRE'S GETTING LOW."

### Need more stone (the camp waits on stone and no rock is marked to quarry)

[MSG] "{NAME}: WE NEED MORE STONE."

### Need more clay (the camp waits on clay and no clay bed is marked to dig)

[MSG] "{NAME}: WE NEED MORE CLAY."

### Need more reed (the camp waits on reed and no reeds are marked to cut)

[MSG] "{NAME}: WE NEED MORE REED."

### The way home is going under (the tide will cut them off before they're wet)

[MSG] "{NAME}: IT'S FILLING IN BEHIND ME!"
[MSG] "{NAME}: THE WAY BACK'S GOING UNDER!"
[MSG] "{NAME}: I'LL BE CUT OFF IF I STAY!"

### The way home, passed along (a colonist heard the shout)

[MSG] "{NAME}: {NAME}'S WAY BACK IS GOING!"
[MSG] "{NAME}: {NAME} WILL BE CUT OFF!"
[MSG] "{NAME}: {NAME}'S CUT OFF OUT THERE!"
[MSG] "{NAME}: CALL {NAME} BACK, NOW!"

### The sea took the wood (a flooded pile, some of it lost)

[MSG] "{NAME}: THE SEA TOOK THE WOOD."

### The sea took the clay

[MSG] "{NAME}: THE SEA TOOK THE CLAY."

### The sea took the reed

[MSG] "{NAME}: THE SEA TOOK THE REED."

### The sea took the stone

[MSG] "{NAME}: THE SEA TOOK THE STONE."

### I'm starving (hunger is low: they walk and work slower)

[MSG] "{NAME}: I'M STARVING."
[MSG] "{NAME}: I NEED TO EAT SOMETHING."
[MSG] "{NAME}: WHEN DID I LAST EAT?"

### I'm frozen (warmth is low)

[MSG] "{NAME}: I'M FROZEN."
[MSG] "{NAME}: CAN'T FEEL MY HANDS."
[MSG] "{NAME}: I NEED A FIRE."

### I can't keep my eyes open (rest is low)

[MSG] "{NAME}: I CAN'T KEEP MY EYES OPEN."
[MSG] "{NAME}: I'M DEAD ON MY FEET."
[MSG] "{NAME}: I HAVE TO SLEEP."

### I'm parched (thirst is low)

[MSG] "{NAME}: I'M PARCHED."
[MSG] "{NAME}: I NEED WATER."
[MSG] "{NAME}: MY MOUTH'S DRY AS SAND."

### The leader is thirsty and the birds are up (thirst is low)

[MSG] "{NAME}: WATER. WATCH THE BIRDS."

### I can't go on (a need is empty; left so, it kills)

[MSG] "{NAME}: I CAN'T GO ON LIKE THIS."
[MSG] "{NAME}: I NEED HELP. I CAN'T GO ON."

### Died of a need (heard by neighbours, passed along; critical)

[MSG] "{NAME}: {NAME} DIDN'T WAKE UP."
[MSG] "{NAME}: {NAME} JUST STOPPED."
[MSG] "{NAME}: {NAME} IS DEAD."

### The fire wants a windbreak (said at sunset until one is begun)

[MSG] "{NAME}: THE FIRE NEEDS A WINDBREAK."

### A sign of a storm (the evening before one; never before the first)

Three signs, in the sim's order. The bar holds 38 characters, so
the speaker's name is left off here and the arrow says who.

[MSG] "THE SWELL'S LONG. AND NO WIND YET."
[MSG] "WHITE CLOUD, HIGH, OUT OVER THE SEA."
[MSG] "A RING ROUND THE MOON."

---

## 5. Refusals

Why an order can't be done. No speaker prefix except where a specific
colonist is the reason.

[MSG] "BRING THE REST OF THE MATERIAL FIRST."
[MSG] "CAN'T BUILD HERE. GROUND'S UNEVEN."
[MSG] "SOMETHING'S IN THE WAY. TRY NEARBY."
[MSG] "THERE'S NO WORK LEFT HERE."
[MSG] "{NAME} WON'T TAKE ORDERS YET."
[MSG] "TOO DEEP TO WORK FROM HERE."
[MSG] "TOO MUCH WORK. LET THEM FINISH SOME."
[MSG] "NOBODY'S BEEN THERE. GO AND LOOK."
[MSG] "IT'S UNDER WATER. WAIT FOR LOW TIDE."
[MSG] "HIGH TIDES WILL TAKE THINGS FROM HERE."

The tide pole. Siting is the decision, and the map does not state
height, so the refusal has to say what is true of the ground.

[MSG] "TOO HIGH FOR EVERYDAY TIDES. GO LOWER."
[MSG] "TOO LOW. IT HAS TO DRY AT LOW TIDE."
[MSG] "THE CAMP COMES FIRST."
[MSG] "THERE IS A POLE ALREADY."

The fire. One at a time, it needs wood in reach, and the ground it
sits on must be out of the water now. Lit where the colony's mark says the
tide comes, it is lit with a warning, not refused. The camp no longer says the
warning: BUILD CAMP is not offered on that ground.

[MSG] "THE HIGHEST TIDES REACH THIS GROUND."
[MSG] "THERE'S A FIRE ALREADY. FEED THAT."
[MSG] "TOO WINDY FOR A FIRE. WAIT IT OUT."
[MSG] "UNDER WATER. LIGHT IT HIGHER UP."

Night. Every job the dark closes says WHICH of firelight's limits
closed it -- no blue in it, three lux at two metres, a 2.7 Hz flicker -- because
a rule the player meets as "nothing happened" teaches nobody. The last
two are about the colony, not the light: they will not go far from the fire in
the dark and they will not go alone.

[MSG] "CAN'T TELL CLAY FROM MUD AT NIGHT."
[MSG] "TOO DARK TO BUILD. WAIT FOR DAY."
[MSG] "TOO DARK TO USE A BLADE. WAIT FOR DAY."
[MSG] "NO MOON TO WORK BY OUT THERE."
[MSG] "NOBODY KNOWS THIS GROUND IN THE DARK."
[MSG] "NOBODY GOES ALONE AT NIGHT. TOMORROW."
[MSG] "TOO FAR FROM THE FIRE. TOMORROW."

The colony menu, opened by a leader on their own.

[MSG] "NOBODY TO TELL YET. FIND THE OTHERS."
[MSG] "THERE'S NOBODY LEFT TO TELL."

---

## 6. Chronicle templates

One line recorded per event. (RALLIED is under section 3, above.)

[CHRON:WOKE] "{LEADER} WOKE ALONE ON THE ISLAND."
[CHRON:FIRST_WOOD] "{NAME} CUT THE FIRST WOOD."
[CHRON:FIRST_STONE] "{NAME} BROKE THE FIRST STONE."
[CHRON:FIRST_CLAY] "{NAME} DUG THE FIRST CLAY."
[CHRON:FIRST_REED] "{NAME} CUT THE FIRST REEDS."
[CHRON:CAMP_BEGUN] "THE CAMP WAS BEGUN."
[CHRON:CAMP_FINISHED] "THE CAMP WAS FINISHED."
[CHRON:DROWNED] "{NAME} DROWNED, {N}M UNDER."
[CHRON:DIED_HUNGER] "{NAME} DIED OF HUNGER."
[CHRON:DIED_COLD] "{NAME} DIED OF COLD."
[CHRON:DIED_EXHAUSTION] "{NAME} DIED OF EXHAUSTION."
[CHRON:DIED_THIRST] "{NAME} DIED OF THIRST."
[CHRON:LEADER_DIED] "{LEADER} DIED. NO SUCCESSOR WAS NAMED."
[CHRON:SPRING_TIDE] "WE LIVED THROUGH THE HIGHEST TIDE."
[CHRON:SEA_LEARNED] "WE KNOW THE TIDE HERE NOW."

FOR APPROVAL (the writer's draft, not yet settled). The lead passing
on when the leader dies and others live: the longest in the colony leads. It
follows LEADER_DIED in the chronicle, and it is the message line the player
sees as control moves to the new leader. {NAME} is who leads now.

[CHRON:SUCCEEDED] "{NAME} LEADS NOW."

The colony's first STABLE evening: held on its own two nights
running. They know what this place is for, so surviving it
reads as a small defiance. The wording first proposed was "SENT HERE TO DIE. TWO
NIGHTS NOW, FED AND WARM."; every CHRON line is one row on screen and the 38-character limit
(checktext.py) is 9 short of that, so this keeps its two clauses and drops
"HERE" and "NOW" rather than truncating a word. Flagged for confirmation.

[CHRON:COLONY_STABLE] "TWO NIGHTS FED AND WARM, ON OUR OWN."

The tide is learned in stages. The rhythm line is the one the colony
can say once it has watched enough tides; which of the three depends on the
coast, not on the colony.

[CHRON:TIDE_ONE_A_DAY] "THE WATER COMES ONCE A DAY."
[CHRON:TIDE_TWO_EVEN] "TWO TIDES A DAY, MUCH THE SAME."
[CHRON:TIDE_TWO_UNEQUAL] "TWO TIDES A DAY. ONE RUNS HIGHER."
[CHRON:HIGH_WATER_MARK] "THE HIGHEST WATER YET IS MARKED."
[CHRON:TIDE_LATER] "THE WATER COMES LATER EACH DAY."
[CHRON:MARK_BEATEN] "THE SEA CAME OVER THE MARK."
[CHRON:SHORE_NAMED] "THIS SHORE HAS A NAME NOW."

The tide pole: made, standing, and taken.

[CHRON:POLE_BEGUN] "A TIDE POLE WAS MARKED OUT."
[CHRON:POLE_UP] "THE TIDE POLE STANDS."
[CHRON:POLE_LOST] "THE SEA TOOK THE TIDE POLE."

The fire: lit, gone out, or put out by the sea. SEV_FIRE_DROWNED is
kept apart from SEV_FIRE_OUT so the record says which happened.

[CHRON:FIRE_LIT] "{NAME} LIT A FIRE."
[CHRON:FIRE_OUT] "THE FIRE WENT OUT."
[CHRON:FIRE_DROWNED] "THE WATER PUT THE FIRE OUT."

The windbreak and the storm.

[CHRON:SCREEN_UP] "THE WINDBREAK STANDS."
[CHRON:STORM_BLOWS] "A STORM CAME IN OFF THE SEA."
[CHRON:STORM_FIRE_OUT] "THE WIND PUT THE FIRE OUT."
[CHRON:STORM_PASSED] "THE STORM WENT OVER."
[NIGHT:STORM_HELD] "THE STORM'S OVER. THE FIRE HELD."
[NIGHT:STORM_LOST] "THE STORM'S OVER. THE FIRE WENT OUT."

A stranger found, alive or dead: who found them, named in the record
rather than left to the shout bus alone.

[CHRON:STRANGER_FOUND_ALIVE] "{NAME} FOUND {LEADER} ALIVE."
[CHRON:STRANGER_FOUND_DEAD] "{NAME} FOUND {LEADER} DEAD."
[CHRON:HEARD_DEATH] "{NAME} HEARD {LEADER} DIE."
[CHRON:TALE_FIRST] "{NAME} STARTED A STORY."
[CHRON:TALE_LAST] "{NAME} FINISHED THE STORY."

Finds, arrivals and what the sea left. The first find of each kind gets a line
on the chronicle screen; wording is a placeholder, not yet settled.

[CHRON:FIND_CLAY] "{NAME} FOUND CLAY."
[CHRON:FIND_ROCK] "{NAME} FOUND ROCK."
[CHRON:FIND_REEDS] "{NAME} FOUND REEDS."
[CHRON:FIND_COCKLES] "{NAME} FOUND COCKLES."
[CHRON:FIND_SAMPHIRE] "{NAME} FOUND SAMPHIRE."
[CHRON:ARRIVED_DROP] "{NAME} CAME TO THE ISLAND."
[CHRON:ARRIVED_WRECK] "{NAME} CAME ASHORE FROM A WRECK."
[CHRON:WRECK_NAME_TAG] "{NAME} FOUND A TAG WITH A NAME ON IT."
[CHRON:WRECK_SHOE] "{NAME} FOUND ONE SHOE."
[CHRON:WRECK_CRATE] "{NAME} FOUND PART OF A CRATE."
[CHRON:WRECK_BODY] "{NAME} FOUND A BODY ON THE SHORE."
[CHRON:WRECK_TALLY] "{NAME} FOUND A POST CUT WITH NOTCHES."

---

## 7. Endure card

Slice goal reached: the camp stands, the first spring tide survived. Quiet,
not triumphant.

[CARD:ENDURE] "THE CAMP STANDS."
[CARD:ENDURE] "THE HIGHEST TIDE CAME AND WENT."
[CARD:ENDURE] "{N} OF YOU ARE STILL HERE."
[CARD:ENDURE] "THE SEA DIDN'T TAKE THE CAMP."

### The morning after the first storm

The ending. One of two, by whether the camp's fire lived; the game adds what
the sea took, then the summary. DRAFTS, as above.

[CARD:STORM_HELD] "THE WIND WENT DOWN."
[CARD:STORM_HELD] "THE FIRE NEVER WENT OUT."
[CARD:STORM_HELD] "{N} OF YOU ARE STILL HERE."

[CARD:STORM_OUT] "THE WIND WENT DOWN."
[CARD:STORM_OUT] "THE FIRE WENT OUT."
[CARD:STORM_OUT] "{N} OF YOU ARE STILL HERE."

[CARD:STORM_NONE] "THE WIND WENT DOWN."
[CARD:STORM_NONE] "THERE WAS NO FIRE."
[CARD:STORM_NONE] "{N} OF YOU ARE STILL HERE."

The picture over it is everyone still alive, on the shore in the morning. After
the reckoning comes one line about the stories told at the fire, the one that
says most (STORM_TOLD, else STORM_MORE), then the last page, which is the end of
the game's story and says that play goes on.

[NIGHT:STORM_TOLD] "YOU HEARD ALL OF {NAME}'S STORY."
[NIGHT:STORM_MORE] "{NAME} HAS MORE TO TELL YOU."
[CARD:THE_END] "THAT WAS THE FIRST STORM."
[CARD:THE_END] "THE GAME ENDS HERE."
[CARD:THE_END] "YOU CAN STAY AND KEEP PLAYING."

---

## 8. Fall cards

The tide keeps running after the fall -- neither card claims
the sea noticed.

### (a) The whole colony gone, the last to the water

[CARD:FALL_ALL] "THE WATER TOOK THE LAST OF YOU."

### (c) The whole colony gone, the last to hunger, cold or exhaustion

[CARD:FALL_NEED] "THE LAST OF YOU IS DEAD."

The game adds what would have kept them alive (screens.c, missed_line), then
the day and the names.

### (b) The leader died, no successor named

[CARD:FALL_LEADER] "{LEADER} DID NOT RISE AGAIN."
[CARD:FALL_LEADER] "NO ONE HAD BEEN NAMED TO FOLLOW."
[CARD:FALL_LEADER] "THE OTHERS ARE STILL OUT THERE."
[CARD:FALL_LEADER] "BUT THERE IS NO ONE TO LEAD THEM."

---

### (d) The leader died and somebody else leads

The game stops for this one. Its first line is how he died, from section 6; the
last is "THERE IS NO ONE ELSE." when that is so. {NAME} is who leads now.

[CARD:LEADER_LOST] "{LEADER} IS DEAD."
[CARD:LEADER_LOST] "YOU ARE {NAME} NOW."
[CARD:LEADER_LOST] "THE OTHERS ARE WAITING FOR YOU."

### (e) Somebody else died

The game stops for this one too, when the shout has been read, or at the next
dawn if nobody heard. The first line is how, from section 6, or NIGHT:GONE;
the second is what the leader had been told of them (section 14): nothing, some
of it, or the whole of it. {NAME} is who died.

[CARD:COMPANION_LOST] "{NAME} IS DEAD."
[CARD:COMPANION_LOST] "YOU NEVER SAT UP WITH THEM."
[CARD:COMPANION_SOME] "{NAME} IS DEAD."
[CARD:COMPANION_SOME] "THERE WAS MORE TO TELL."
[CARD:COMPANION_ALL] "{NAME} IS DEAD."
[CARD:COMPANION_ALL] "YOU HEARD THEIR WHOLE STORY."

---

## 9. Help (pause menu)

[HELP] "D-PAD MOVE   A ACT   R1 COLONY MENU"
[HELP] "B BACK   X SPEED   L1 ZOOM"
[HELP] "SELECT PEOPLE   Y CHRONICLE"

---

## 10. In danger (the colony menu)

The colony's standing order for when the way home is closing: the player's
choice. One name per order, in the sim's order
(`SIM_DANGER_*`); the first is the default. The menu and the message line
show it as `IN DANGER: <NAME>`.

[DANGER] "TO HIGH GROUND"
[DANGER] "FOLLOW ME"
[DANGER] "TO THE CAMP"

When the order changes, the chronicle records one of these:

[CHRON:DANGER_HOME] "{LEADER}: IN DANGER, TO HIGH GROUND."
[CHRON:DANGER_FOLLOW] "{LEADER}: IN DANGER, FOLLOW ME."
[CHRON:DANGER_CAMP] "{LEADER}: IN DANGER, TO THE CAMP."

---

## 11. Talk at the fire

Approved as the starting set. One line,
said at a lit fire in the awake evening, and most evenings nothing is said.
A remark is `{NAME}: ` and 29 characters of speech. **The order of the lines
is the sim's table (`src/sim/talk.c`)**: add or move a line there too, or the
game-layer test fails.

Every heading names the register and whose lines they are. Struggling is the
bare, practical register; stable is the personal one. A colonist says
only their own origin's lines, or the lines anyone may say. A `[REPLY]`
line is the one answer its remark can get, from somebody else at the fire,
and it is rare.

### Struggling: anyone

Two of these are the leader's alone (NOBODY GO OUT ALONE, WE EAT IN THE
MORNING); the sim holds that.

[MSG] "{NAME}: THE WATER'S SALT AGAIN."
[MSG] "{NAME}: WE NEED WOOD BEFORE DARK."
[MSG] "{NAME}: THAT'S THE LAST OF THE FOOD."
[MSG] "{NAME}: TIDE'S HIGHER THAN YESTERDAY."
[MSG] "{NAME}: NOBODY GO OUT ALONE."
[MSG] "{NAME}: SOMEONE'S STILL OUT THERE."
[MSG] "{NAME}: WE EAT IN THE MORNING."
[MSG] "{NAME}: I'M NOT HUNGRY."
[MSG] "{NAME}: SLEEP. I'LL SIT UP."
[MSG] "{NAME}: IT'LL BE WET BY SECOND TIDE."

### Struggling: origin three

[MSG] "{NAME}: WE HAD SLUICES FOR THIS."

### Struggling: origin one

[MSG] "{NAME}: THAT'S A BAD RACK WIND."

### Struggling: origin two

[MSG] "{NAME}: IT'S NOT EVEN COLD YET."

### Struggling: origin four

[MSG] "{NAME}: AT HOME THE SUN DRIES IT."
[MSG] "{NAME}: WE'D HAVE A BELL FOR THIS."
[MSG] "{NAME}: HOW LONG DOES THIS DARK LAST?"

### Struggling: origin five

[MSG] "{NAME}: SOMEONE SHOULD SEE TO THAT."
[MSG] "{NAME}: WE HAD PEOPLE FOR THIS."

### Struggling: origin six

[MSG] "{NAME}: A MONTH'S WATER, AT HOME."
[MSG] "{NAME}: CHECK WHO'S BEEN AT IT."

### Struggling: origin seven

[MSG] "{NAME}: AT HOME THAT FALL KILLS YOU."
[MSG] "{NAME}: NOBODY CARRIES ME HERE."

### Struggling: origin eight

[MSG] "{NAME}: WE DRAW FOR IT."
[MSG] "{NAME}: EQUAL SHARES. EVERYONE."

### Struggling: origin nine

[MSG] "{NAME}: I'LL TRADE YOU MY SHARE."
[MSG] "{NAME}: YOU OWE ME A MORNING."

### Stable: origin one

[MSG] "{NAME}: MY SISTER HAS THE RACKS NOW."
[MSG] "{NAME}: SHE'LL HAVE HAD A GOOD YEAR."
[MSG] "{NAME}: STORMS TOOK THE RACKS DOWN."
[MSG] "{NAME}: I MISS THE RACKS IN WIND."
[MSG] "{NAME}: THEY ASKED. I ANSWERED."
[REPLY] "{NAME}: AND?"
[MSG] "{NAME}: EVERYONE KNEW WHERE I SAT."

### Stable: origin two

[MSG] "{NAME}: NOBODY LOCKS ANYONE UP THERE."
[MSG] "{NAME}: THEY JUST TAKE YOU OUT."
[MSG] "{NAME}: MY BOY'S NINE THIS WINTER."
[REPLY] "{NAME}: WHAT'S HIS NAME?"
[MSG] "{NAME}: IT WAS ONCE. ONE TIME."
[MSG] "{NAME}: ASK SOMEONE WHO WAS THERE."
[MSG] "{NAME}: THEY SHUT THE DOOR QUIETLY."

### Stable: origin three

[MSG] "{NAME}: MY DAUGHTER HAD A JOB."
[MSG] "{NAME}: MY DAUGHTER'S STILL AT HOME."
[MSG] "{NAME}: WE DRAINED THAT WHOLE BAY."
[MSG] "{NAME}: IT WAS ALL DONE ON PAPER."
[MSG] "{NAME}: SOMEONE WILL NOTICE."
[REPLY] "{NAME}: NO."
[MSG] "{NAME}: I PUT MY NAME AT THE TOP."
[MSG] "{NAME}: FOUR HUNDRED SIGNED IT."

### Stable: origin four

[MSG] "{NAME}: SIX YEARS. THEN I GO HOME."
[MSG] "{NAME}: THAT'S ANOTHER DAY MARKED."
[MSG] "{NAME}: I'D NEVER SEEN A WHOLE NIGHT."
[MSG] "{NAME}: THE BOOK'S NEVER BEEN WRONG."
[REPLY] "{NAME}: NOBODY'S COME BACK."

### Stable: origin five

[MSG] "{NAME}: I HAD A SEAT AT THE TABLE."
[MSG] "{NAME}: TWELVE YEARS, THE COURT SAID."
[MSG] "{NAME}: MY BROTHER WON'T LAST LONG."
[REPLY] "{NAME}: AND THEN?"

### Stable: origin six

[MSG] "{NAME}: IT RAINED ONCE. I WAS SIX."
[MSG] "{NAME}: LISTEN TO IT."
[MSG] "{NAME}: I NEVER WENT SHORT."

### Stable: origin seven

[MSG] "{NAME}: I WAS MEASURED AT FOUR."
[MSG] "{NAME}: MOTHER KNEW FROM THE START."
[MSG] "{NAME}: IT WAS THE RIGHT THING."
[REPLY] "{NAME}: FOR WHO?"

### Stable: origin eight

[MSG] "{NAME}: EVERYONE KNEW EVERYONE."
[MSG] "{NAME}: I WATCHED THEM GO EVERY YEAR."
[MSG] "{NAME}: I VOTED FOR THE DRAW."

### Stable: origin nine

[MSG] "{NAME}: THE FLOOR MOVED AT HOME."
[MSG] "{NAME}: MY KIDS' NAME IS CLEAN."
[MSG] "{NAME}: I HOPE THE MONEY WENT IN."

The five ways of arriving opened, approved with their lines.
Origins ten to fourteen, in this order: SPENT, FORFEIT, CARRIER, MISFILED,
FOLLOWER.

### Stable: origin ten

SPENT

[MSG] "{NAME}: I HAD MY YEARS. THAT'S FAIR."
[MSG] "{NAME}: NOBODY KEEPS THE OLD ONES."
[MSG] "{NAME}: I'M NOT SORRY. MY TURN CAME."
[REPLY] "{NAME}: AND YOU'RE STILL HERE."

### Stable: origin eleven

FORFEIT

[MSG] "{NAME}: MY OWN SIDE SIGNED ME AWAY."
[MSG] "{NAME}: I FOUGHT FOR THEM ONCE."
[REPLY] "{NAME}: AND THIS IS THE THANKS."
[MSG] "{NAME}: I HEAR THEY GOT THEIR PEACE."

### Stable: origin twelve

CARRIER

[MSG] "{NAME}: SIT AS CLOSE AS YOU LIKE."
[MSG] "{NAME}: NOBODY SAID WHAT IT WAS."
[MSG] "{NAME}: MAYBE SHE ONLY HAD A COLD."
[REPLY] "{NAME}: MAYBE SO."

### Stable: origin thirteen

MISFILED

[MSG] "{NAME}: TWO OF US HAD THE SAME NAME."
[MSG] "{NAME}: I TOLD THEM. NO ONE LISTENED."
[MSG] "{NAME}: NO ONE HERE CAN FIX THE LIST."
[REPLY] "{NAME}: NO ONE THERE CAN EITHER."

### Stable: origin fourteen

FOLLOWER

[MSG] "{NAME}: I WASN'T SENT. I FOLLOWED."
[MSG] "{NAME}: THE CLERK SAID THINK IT OVER."
[MSG] "{NAME}: I'D FILL IN THE FORM AGAIN."

### Struggling: anyone

FOR APPROVAL (the writer's draft, not yet settled). Said once by each
colonist, the first evening at the fire after they reach the top step of
practice in any work; the sim says it, never the chance. What they learned is
this place, not the trade.

[MSG] "{NAME}: I KNOW THIS GROUND NOW."

### Struggling: anyone

Said once a run, at a lit fire, when the colony has gathered each kind,
lit a fire, rallied everyone and watched a high water, and no camp is begun
It is the only pointer to BUILD CAMP, which is not offered until then.

[MSG] "{NAME}: WE HAVE WHAT A CAMP NEEDS."

---

## 12. First day

The first day's standing line one at a time, small and dim in
a corner of the map, in the colony's voice. Each clears on its own signal
(the leader's first drink, the first fire lit, the first stranger hailed or
rallied, the camp placed); the line shows the first one not yet met, in this
order. The others come before the camp. Gone for the run once all four
clear or at the second dawn. No pointer, no checklist, no explanation.

[GOAL] "FIND FRESH WATER FIRST."
[GOAL] "A FIRE BEFORE DARK."
[GOAL] "THE OTHERS ARE OUT THERE. FIND THEM."
[GOAL] "A CAMP WHERE THE SEA WON'T REACH."

---

## 13. The leader at his needs

What the leader is doing for himself, on the message line with how full that
need is ("DRINKING 40%"), while he stands at it. One word each, a verb in -ING
like his work's (QUARRYING, DIGGING); the percent follows it, so a word is 18
characters at most.

[STATUS:EATING] "EATING"
[STATUS:WARMING] "WARMING"
[STATUS:SLEEPING] "SLEEPING"
[STATUS:DRINKING] "DRINKING"

---

## 14. The night's stories

After dark, at a lit fire, the leader can sit down with one person and they
tell the next part of their own story: three parts, three nights, one person a
night. Each line of a part comes up under the picture of the two of them, four
at most. `[TALE:<origin>_<part>]`; the origins are the ones people can have.

With nobody else up at the fire the leader can sit alone, and it is a part of
his own. `_TO` marks a line said to whoever is listening: it is left out then.

What makes them work: things you could touch, then the one that mattered. They
say what happened and leave out how it felt. A last line may be about here.

### Origin one

[TALE:1_1] "WE DRIED SEAWEED ON RACKS."
[TALE:1_1] "EVERY HOUSE OWED A WEIGHT OF IT."
[TALE:1_1] "I COULD COUNT BEFORE I COULD SWIM."

[TALE:1_2] "MEN CAME TWICE A YEAR TO WEIGH IT."
[TALE:1_2] "THEY ASKED ME WHO WAS SHORT."
[TALE:1_2] "I TOLD THEM. IT WAS ALWAYS TRUE."
[TALE:1_2] "MY HOUSE ATE IN THE BAD YEARS."

[TALE:1_3] "THEN NEW MEN CAME, WITH NEW BOOKS."
[TALE:1_3] "THEY ASKED EVERYONE ABOUT ME."
[TALE:1_3] "EVERYONE TOLD THEM THE TRUTH."
[TALE:1_3_TO] "DON'T ASK ME WHO TAKES EXTRA."

### Origin two

[TALE:2_1] "I WORKED A KILN. STONE SHED, SNOW."
[TALE:2_1] "YOU EAT STANDING UP IN THE COLD."
[TALE:2_1] "YOU NEVER LET THE FIRE DROP."
[TALE:2_1] "THIS ONE'S LAID WRONG. I'LL FIX IT."

[TALE:2_2] "I HIT A MAN. HE SWUNG FIRST."
[TALE:2_2] "THEY SAY IT WAS THREE TIMES."
[TALE:2_2] "IT WAS ONCE."

[TALE:2_3] "THEY CAME THE SAME EVENING."
[TALE:2_3] "SOFT VOICES. ONE HELD MY COAT."
[TALE:2_3] "MY BOY WAS ASLEEP UPSTAIRS."
[TALE:2_3] "I DIDN'T ASK THEM TO WAKE HIM."

### Origin three

[TALE:3_1] "WE LIVED LOWER THAN THE SEA."
[TALE:3_1] "PUMPS AND DYKES, DAY AND NIGHT."
[TALE:3_1] "MY FAMILY KEPT ONE GATE."
[TALE:3_1] "YOU NEVER STOPPED HEARING WATER."

[TALE:3_2] "ONE YEAR THEY DIDN'T NEED US."
[TALE:3_2] "I WROTE A LETTER. PEOPLE SIGNED IT."
[TALE:3_2] "FOUR HUNDRED OF THEM."
[TALE:3_2] "I WAS PROUD OF THAT."

[TALE:3_3] "THEY SENT A POLITE ANSWER."
[TALE:3_3] "THEN THEY TOOK EVERYONE WHO SIGNED."
[TALE:3_3] "MY DAUGHTER HADN'T SIGNED."
[TALE:3_3] "SHE'S STILL AT HOME."

### Origin four

[TALE:4_1] "WE HAD TWO SUNS. ONE WAS ALWAYS UP."
[TALE:4_1] "WE SLEPT WHEN THE BELLS SAID."
[TALE:4_1] "I RANG ONE OF THEM."
[TALE:4_1] "I NEVER SAW DARK LIKE THIS."

[TALE:4_2] "PEOPLE PAID ME TO RING IT LATE."
[TALE:4_2] "IT HURT NOBODY FOR YEARS."
[TALE:4_2] "THEN A WATER CREW SLEPT IN."
[TALE:4_2] "AN OLD MAN DIED OF IT."

[TALE:4_3] "THE BOOK GIVES SIX YEARS FOR THAT."
[TALE:4_3] "SIX YEARS, AND THEY FETCH YOU BACK."
[TALE:4_3] "I CUT A MARK EVERY MORNING."
[TALE:4_3_TO] "TELL ME IF I MISS ONE."

### Origin five

[TALE:5_1] "OUR TOWN WAS CUT INTO THE ICE."
[TALE:5_1] "BLUE LIGHT. WARM ROOMS."
[TALE:5_1] "I NEVER LEARNED THE COOK'S NAME."

[TALE:5_2] "ONE OF US WOULD GET THE HOUSE."
[TALE:5_2] "MY BROTHER GOT TO THE COURT FIRST."
[TALE:5_2] "THEY READ OUT MY LETTERS."
[TALE:5_2] "I DIDN'T WRITE ALL OF THEM."

[TALE:5_3] "TWELVE YEARS, THEY SAID."
[TALE:5_3] "ONLY THE COOK LOOKED UP."
[TALE:5_3] "I ASKED HER NAME."
[TALE:5_3] "SOMEONE WILL SEND FOR ME."

### Origin six

[TALE:6_1] "IT RAINED ONCE WHERE I LIVED."
[TALE:6_1] "WE ALL STOOD OUT IN IT."
[TALE:6_1] "WATER CAME UP FROM UNDER STONE."
[TALE:6_1] "EVERY DROP WENT THROUGH A METER."

[TALE:6_2] "I PUT A PIPE ROUND MY METER."
[TALE:6_2] "I HAD ENOUGH. I TOOK MORE."
[TALE:6_2] "I SOLD IT FOR YEARS."

[TALE:6_3] "THE WOMAN NEXT DOOR NOTICED."
[TALE:6_3] "HER WATER RAN SLOW. THAT WAS ME."
[TALE:6_3] "SHE HAD TWO SMALL CHILDREN."
[TALE:6_3_TO] "I TAKE ONE SHARE HERE. COUNT IT."

### Origin seven

[TALE:7_1] "EVERY ROOF WAS LOW WHERE I LIVED."
[TALE:7_1] "A FALL COULD KILL YOU THERE."
[TALE:7_1_TO] "I GREW TALL. YOU CAN SEE THAT."

[TALE:7_2] "THEY MEASURED US WHEN WE WERE FOUR."
[TALE:7_2] "THE TALL ONES GO WHEN THEY'RE GROWN."
[TALE:7_2] "SO I ALWAYS KNEW THE YEAR."
[TALE:7_2] "THEY GAVE ME THE BEST BED."

[TALE:7_3] "THEY WERE KIND. THEY CARRIED ME."
[TALE:7_3] "NOBODY LET ME LIFT A THING."
[TALE:7_3] "I CARRIED WOOD TODAY."
[TALE:7_3] "LEAVE ME THE HEAVY ONES."

### Origin eight

[TALE:8_1] "ONE VALLEY, WITH CLIFFS ALL ROUND."
[TALE:8_1] "FRUIT GREW UP THE WALLS."
[TALE:8_1] "IT FED SO MANY AND NO MORE."
[TALE:8_1] "WE ALL KNEW THE NUMBER."

[TALE:8_2] "EVERY YEAR WE DREW FOR WHO WENT."
[TALE:8_2] "I STOOD AT THE EDGE AND WAVED."
[TALE:8_2] "I VOTED TO KEEP IT. WE ALL DID."

[TALE:8_3] "THIS YEAR IT WAS ME."
[TALE:8_3] "I SAID IT WAS FAIR. I PACKED."
[TALE:8_3] "I SAID IT TO EVERY ONE OF THEM."
[TALE:8_3] "THEY STOOD AT THE EDGE AND WAVED."

### Origin nine

[TALE:9_1] "WE HAD NO LAND. WE LIVED ON RAFTS."
[TALE:9_1] "THE SEA WENT UP AND DOWN UNDER US."
[TALE:9_1] "NOBODY LIT A FIRE. NOT EVER."
[TALE:9_1] "I STILL DON'T TURN MY BACK ON IT."

[TALE:9_2] "YOU PAID FOR THE SPOT YOU STOOD ON."
[TALE:9_2] "MY FATHER OWED. THEN I OWED."
[TALE:9_2] "MY CHILDREN WERE NEXT."

[TALE:9_3] "IF YOU WENT, IT WAS ALL PAID."
[TALE:9_3] "THE PAPER SAID FOURTEEN YEARS."
[TALE:9_3] "NOBODY BELIEVES THE FOURTEEN YEARS."
[TALE:9_3] "I HOPE THEY CROSSED OUR NAME OFF."

### Origin ten

[TALE:10_1] "I FIXED BOATS. FORTY YEARS."
[TALE:10_1] "MY HANDS KNEW IT WITHOUT ME."
[TALE:10_1] "THEN THEY STARTED TO SHAKE."

[TALE:10_2] "MY SON HAS THE YARD NOW."
[TALE:10_2] "OLD PEOPLE GO. HE HAD TO SIGN."
[TALE:10_2] "I HELD THE PAPER STILL FOR HIM."

[TALE:10_3] "HE CRIED. I SAID I WAS TIRED."
[TALE:10_3] "I WASN'T."
[TALE:10_3] "WHAT ELSE HERE NEEDS FIXING?"

### Origin eleven

[TALE:11_1] "I HELD A BRIDGE FOR NINE DAYS."
[TALE:11_1] "THERE WERE TWENTY OF US."
[TALE:11_1] "WE KEPT IT."

[TALE:11_2] "THEN BOTH SIDES SAT DOWN TO TALK."
[TALE:11_2] "THE OTHER SIDE ASKED FOR US."
[TALE:11_2] "OURS SAID YES BEFORE LUNCH."

[TALE:11_3] "MY CAPTAIN READ OUT THE NAMES."
[TALE:11_3] "HE LEFT HIS OWN OFF."

### Origin twelve

[TALE:12_1] "MY SISTER HAD A COUGH."
[TALE:12_1] "THEY PUT A MARK ON OUR DOOR."
[TALE:12_1] "PEOPLE CROSSED THE ROAD."
[TALE:12_1_TO] "YOU CAN SIT CLOSER THAN THAT."

[TALE:12_2] "THEY CAME FOR ONE OF US."
[TALE:12_2] "THEY COULDN'T TELL WHICH."
[TALE:12_2] "I SAID IT WAS ME."

[TALE:12_3] "SHE WATCHED FROM THE WINDOW."
[TALE:12_3] "SHE'LL HAVE GOT BETTER. PEOPLE DO."
[TALE:12_3_TO] "NOBODY HERE HAS COUGHED YET."

### Origin thirteen

[TALE:13_1] "I MENDED CLOCKS. THAT'S ALL I DID."
[TALE:13_1] "MEN CAME TO THE DOOR WITH MY NAME."
[TALE:13_1] "THERE WERE TWO OF US WITH IT."

[TALE:13_2] "THE OTHER ONE LIVED UP THE HILL."
[TALE:13_2] "I TOLD THEM. THEY WROTE IT DOWN."
[TALE:13_2] "THEY SAID EVERYONE SAYS THAT."

[TALE:13_3] "HE BOUGHT A CLOCK FROM ME ONCE."
[TALE:13_3] "HE PAID LATE."
[TALE:13_3] "I WONDER IF HE KNOWS."

### Origin fourteen

[TALE:14_1] "NOBODY SENT ME. I ASKED TO COME."
[TALE:14_1] "THEY THOUGHT I WAS JOKING."
[TALE:14_1] "I FILLED IN THE FORM TWICE."

[TALE:14_2] "THEY SENT MY HUSBAND IN SPRING."
[TALE:14_2] "HIS OTHER BOOTS WERE BY THE DOOR."
[TALE:14_2] "I LOOKED AT THEM FOR A MONTH."

[TALE:14_3] "I THOUGHT I'D LAND WHERE HE DID."
[TALE:14_3] "IT'S A BIG SEA."
[TALE:14_3] "I LOOK AT EVERY SHOE ON THE BEACH."
[TALE:14_3] "I'D KNOW HIS."

### Around them

The two closing lines under a part, the bar's line when somebody is up, what a
person says once an evening until the player has sat down for the first time,
and why somebody won't talk (every one says what would change it).

[NIGHT:SEEN] "SOMEONE'S THERE. GO AND TALK TO THEM."
[NIGHT:MORE] "THERE'S MORE. ANOTHER NIGHT."
[NIGHT:ALL] "THAT WAS ALL OF IT."
[NIGHT:UP] "{NAME} IS BY THE FIRE."
[NIGHT:ALONE] "NOBODY ELSE IS HERE."
[NIGHT:ASLEEP] "THE OTHERS ARE ASLEEP."
[NIGHT:GRASS_GREEN] "THE GRASS IS GREEN AGAIN."
[NIGHT:GRASS_BROWN] "THE LEAVES ARE TURNING."
[NIGHT:GRASS_DRY] "THE GRASS IS DRYING OUT."
[NIGHT:GRASS_DULL] "THE GRASS IS DYING BACK."
[NIGHT:FIRE_WOOD] "A FIRE TAKES 3 WOOD. YOU HAVE {N}."
[NIGHT:GONE] "{NAME} DIDN'T COME BACK."
[NIGHT:NOT_BACK] "{NAME} ISN'T BACK. LOOK {NAME}."
[NIGHT:NOT_BACK_N] "{NAME} AND {N} MORE AREN'T BACK."
[NIGHT:CALL] "{NAME}: COME AND SIT DOWN."
[NIGHT:STORM] "{NAME}: WHEN THE STORM'S OVER."
[NIGHT:MISSING] "{NAME}: ONE OF US IS STILL OUT THERE."
[NIGHT:THIRSTY] "{NAME}: WATER FIRST. THEN I'LL TALK."
[NIGHT:HUNGRY] "{NAME}: I CAN'T THINK. I'M HUNGRY."
[NIGHT:TIRED] "{NAME}: LET ME SLEEP. TOMORROW."
