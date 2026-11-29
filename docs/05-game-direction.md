# Game direction — the jumping fleet

Status: **direction declared by the owner** (2026-11-29). Decision record: D21 in `docs/02-implementation-plan.md`.
This document says what UnrealCitizen is about. The architecture of D20 (`docs/04-persistent-universe.md`) is the
means. Phase 0 continues as planned; §10 lists which of its choices this direction changes.

UnrealCitizen does **not** reproduce the planets and moons of Stanton, Pyro and Nyx. Star systems are **generated,
randomized and episodic**. The persistent part of the universe is humanity's fleet, not the places it visits.

## 1. The premise

A strand of humanity lives aboard a **constellation of jump-capable space stations**. It jumps into a star system and
stays only as long as the system is safe enough. Each time, alien and robotic life begin to threaten the fleet, and
within a few months (in game time and wall-clock time) staying becomes untenable.

Each arrival sets off a breakneck race. People gather materials, advance science and stock the stations, then jump away
before it is too late. Rival human factions compete for prestige, exotic materials, alien artifacts and technology,
against each other, against the clock and against the system's alien and robotic adversaries. **In the end they have to
jump together.** A **court** keeps a semblance of order and common purpose among them.

## 2. Pillars

1. **Danger and departure.** Each system is a place you will have to leave. The threat grows where everyone can see it,
   the departure window closes, and the jump is the climax of every episode. Whatever is left behind is lost.
2. **Generated, episodic systems.** Each episode is a new system that no player has seen. Survey, discovery and the
   first claims matter because the map is new for everyone.
3. **Spacecraft are the protagonists.** Ships are homes, tools, status and the only way off a world. They are physical
   (Newtonian flight, physical cargo after D16, damage and repair), owned and named, and they can be lost.
4. **Rivals bound to one fleet.** Factions compete hard, but none survives alone. The jump, the stations and the court
   force cooperation at the moments that matter.
5. **Culture, not alignment.** Factions differ in how they live: their lifestyle, their culture and the part of Earth
   their ancestors came from. They are not good or evil, and they are not technology tiers or play-style classes (§7).

**Inspirations, for feel only.** The danger and the jump away come from *Battlestar Galactica* and *Homeworld*. The
human factions in space come from *StarCraft*, *The Expanse*, *Gundam*, *Star Wars* and *Warhammer 40,000*. The weight
of spacecraft comes from *The Expanse*, *Star Trek* and *Star Wars*. The cultural grounding of factions comes from *The
Expanse* and *Cyberpunk*. **Nothing is taken from these works**: no names, characters, factions, species, ship designs,
places, plots, music or iconography. Everything in UnrealCitizen is its own.

## 3. The episode

An **episode** is one stay in one system, a few months long. The game calendar runs with the wall clock, so an episode
is a season of real time, and every player on a shard lives through the same episode.

| Phase | What the fleet does | What the system does |
| --- | --- | --- |
| **Arrival** | Jump in, take stock, launch surveys; the court publishes the first assessment | Mostly unaware; the first signs of life and machines |
| **Land grab** | Claim sites, set up outposts, mine and salvage, hunt for artifacts; rival factions race | Local reactions where humans dig, fly and fight |
| **Escalation** | Push deeper for the best materials and artifacts, defend what you hold, haul it home | Adversaries spread, adapt and coordinate; whole regions become unsafe |
| **Evacuation** | The court calls the departure window; everyone hauls to the stations and docks | Pressure peaks around the stations and the haul routes |
| **Jump** | The constellation jumps together; whatever is not aboard is left behind | — |

**The threat clock.** Threat rises with time *and* with human activity. Extraction, noise, combat and disturbing alien
sites all make it rise faster, so the greed that makes a faction rich also hastens the end for everyone. Each faction
can see the threat in the court's published security assessment, but no faction can stop it alone.

**Proposed for the owner** (§11): the jump costs resources (fuel and exotics, more for a heavier fleet). Gathering then
does more than enrich factions: it decides what the fleet can carry and whether it can jump at all.

## 4. The fleet

The constellation of stations is the persistent home: hangars, markets, faction quarters, laboratories and the court.
Stations hold the stockpiles (materials, research, artifacts) and the ships. In D20 terms the fleet is the durable
state of a shard, and the system is that shard's current episode.

| Carries across a jump | Left behind |
| --- | --- |
| Stations, their stockpiles and docked ships | Outposts, claims and anything built in the system |
| Characters aboard, faction standing, prestige, court record | Ships and cargo not docked when the jump happens |
| Research and technology learned, artifacts brought aboard | The system's map, sites and adversaries |

## 5. Generated star systems

- **One seed per episode.** A canonical Rust generator (in the `uc-rules` family) turns the episode seed and the
  generator version into the system. Every client, server, verifier and bot (D20 §2, §7) derives the same system, so
  the system never has to be sent over the network. The universe seed already in the D20 register (§4: a 32-byte
  universe seed) is the anchor.
- **Canonical vs presentation layers.** Anything that decides outcomes is canonical and computed in Rust: orbits, frames,
  body radii, gravity and atmosphere, terrain heights and collision where ships land, resource fields, sites, and
  adversary placement. What only changes the look can be generated in Unreal from the same seed: surface detail,
  vegetation, clouds and sky.
- **Contents.** Stars (including binaries), planets, moons, belts, gas giants, anomalies, alien biomes, derelicts,
  robotic installations and artifact sites.
- **Variety with bounds.** Every system can be survived for one episode, but each puts the pressure somewhere else (for
  example a dense belt with no good landing sites, a dead system full of ruins, a radiation-storm binary, a life-rich
  garden world). Archetypes and their bounds are design data, reviewed like the D20 register.
- **No Star Citizen locations.** Stanton, Pyro and Nyx and their bodies, stations and landing zones are not reproduced.
  Whether Star Citizen's planet materials and ground-cover kits may feed the generator as assets is an open question
  (§11).

## 6. Adversaries

- **Alien life** ranges from ecosystems to intelligence: native biomes and fauna that react to intrusion, life that
  spreads between worlds, and rarer, stranger presences tied to artifact sites. It is not one species or one army.
- **Robotic life** is a machine presence of unknown origin. Its automated networks mine, build, defend and replicate,
  and they learn from how humans fight them.
- Both escalate with the threat clock (§3) and both are original designs. Their behaviour is canonical rules wherever
  it decides outcomes, so it runs headless like the D20 NPC bots (§7).

## 7. Human factions

**Rules for factions.** A faction is defined by **how its people live**: its daily life, values, family and work, how it
treats ships and the land, and the part of Earth its ancestors came from. A faction is not good or evil, and it is not a
technology tier or a play-style class. Any faction can pilot, mine, fight, trade or do research; their differences are
priorities, customs, aesthetics and politics. Each faction records its origin, its way of life, what it prizes
(prestige, exotic materials, artifacts or technology), its ships and how it stands with the court. Origins are written
with care and specificity, not as stereotypes.

**Draft sketches** (placeholders for the owner to replace; names are working titles):

| Working title | Origin | Way of life | Prizes | With the court |
| --- | --- | --- | --- | --- |
| Hullborn | Maritime Southeast Asia | Generations living aboard family-owned ships, rarely docked; pilots and haulers for hire | Their hulls' lineage and age | Pragmatic; trade service for docking rights |
| The Bazaar | West African coastal megacities | Run the stations' markets, media and finance; patronage and spectacle | Prestige and wealth that can be shown | Power brokers who buy influence |
| Altiplano Cooperative | The Andes | Mining and soil-making heritage; communal work rotations; the push to set foot on worlds | Ground, minerals and growing things | Want time in each system; argue against early jumps |
| Arcology Houses | East Asian megacity corporations | Corporate families, laboratories and patents; long-term planning | Technology and artifacts | Litigators; use the court to protect claims |
| Old Orbit | Northern Europe | Consensus institutions and engineering guilds that keep the jump drives running | Keeping the fleet whole | Founders and custodians of the court |

## 8. The court

The court keeps order and a common purpose among rivals who must jump together.

- **Assesses and decides.** It publishes the security assessment, calls the departure window and sets the jump.
- **Allocates.** It assigns docking, jump capacity and evacuation priority when there is not room for everything.
- **Adjudicates.** It rules on claims, salvage, theft and violence, and it can sanction factions and players.
- **Records.** Prestige and standing are what the court records, so they carry across jumps (§4).

In D20 terms, the court's rulings are durable records written through core commands and fenced grants. Who sits on the
court and how much players take part in it are open (§11).

## 9. Spacecraft

Ships stay at the centre of the work already done: physical cargo (D16), first-person walking aboard (WP-N4), seats,
doors and lifts (WP-P5, WP-P6), Ship Link and the Garage (WP-M1, WP-M2), and flight from Phase 1 of D20. For now the
ships, stations and interiors are still read from the player's own Star Citizen installation through the viewer's
pipeline. Whether ships remain the only Star Citizen content in the game, or are later replaced by original assets, is
open (§11).

## 10. What this changes in the plan

- **D20 architecture: unchanged.** Peer authority, the deterministic core, `persistd`, the phases and their gates all
  stand. Generation fits the deterministic core: a seed and a generator version replace shipped world data.
- **Phase 1 and the first slice.** "Quantum-travel to a planet or moon and land" now targets a **generated body from a
  fixed seed**. The station is a fleet station; until there are fleet stations, a Star Citizen station interior stands
  in. Jumps between systems and episodes are not in the first slice.
- **WP-N3.** Its station and ship candidates stand. Its body records now serve as reference ranges for the generator
  (radius, gravity, atmosphere, landing areas), not as the slice's destination.
- **WP-N7: narrowed** (owner, 2026-11-29) to Star Citizen's planet **surface materials and ground cover**, as asset
  kits a generator could drive. It does not reconstruct Star Citizen's planets, moons or systems at all: no heights,
  body parameters, frames or locations. Its first pass (the Hurston spike) found that the game generates surfaces at
  run time from a seed over authored layers. Its elevation sample is an **aesthetic reference** for what a planet in
  Star Citizen's style looks like, not an input: UnrealCitizen does not use it directly.
- **Synthetic planet data in Phase 0** (owner, 2026-11-29) becomes the first step toward the generator rather than a
  stopgap.
- **The viewer is unaffected.**

## 11. Open owner decisions

- Episode length (a "few months": a fixed number of weeks, or set by the threat?) and whether the game calendar runs at
  exactly 1:1 with the wall clock.
- Whether the jump costs resources, and what happens to a fleet or a station that cannot pay.
- What happens to players who miss the jump: lost ships, rescued characters, or a way to follow later.
- Shards and fleets: one fleet per shard, or several fleets sharing a system.
- The court: who sits on it (factions, elected players, NPCs) and how much of it players run.
- The faction list and each faction's bible (§7 is a draft).
- Players and factions: whether players choose a faction, are born into one, or can change.
- Whether Star Citizen planet materials and ground-cover kits (studied by WP-N7) may be used under the generator, and whether ships stay
  Star Citizen assets long term.
- Adversary designs: the alien life and the robotic presence get their own design documents before any build work.

## 12. Next steps (proposed, not yet briefed)

| Proposed WP | Scope |
| --- | --- |
| W1 System generator spike | Rust, deterministic: seed → star, bodies, orbits and frames; Windows/Linux hash equality like WP-N2; feeds Phase 1's generated body |
| W2 Episode and threat model | The phases, the threat clock and its inputs, the departure window; simulated with headless bots |
| W3 Faction bible | The faction list and one document per faction, from §7 |
| W4 Court rules | Assessment, allocation and adjudication as core commands and fenced grants |
| W5 Adversary design | Alien life and robotic presence: design documents, then canonical behaviour rules |
