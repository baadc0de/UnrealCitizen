# Episodes, jump cores and stragglers

Status: **owner decisions** from a design session on 2026-11-29, under D21 (`docs/05-game-direction.md`). Lines marked
*proposed* were suggested in that session and not explicitly confirmed; the open questions are in §7.

This document fixes how an episode runs, how jump cores stake claims and feed the jump, and what happens to players
left behind. It does not yet cover professions, the wider economy, adversary behaviour, organizations or new players.

## 1. The episode

An episode is one stay in one generated system. It has two halves:

| Phase | When | What it is about |
| --- | --- | --- |
| **The claim** (working name) | From arrival until the court announces the jump date | Survey, buy and stake jump cores, mine and build, fill cores, push cores outward |
| **The scramble** | From the announcement until the jump | Bring full cores and exotics to the mothership, give up claims, evacuate |

**The fleet jumps when two conditions are met:**

1. **The minimum stay has passed.** In the fiction this is the court's decision. In practice it is the game master's
   call, used to set the pace of the episode. Nobody knows the date for **at least the first 70 %** of the episode.
   The date is announced publicly and all at once; there is no staggered release to insiders, because back channels
   would leak it anyway.
2. **The jump resource counter is full.** It needs exotics (handed to the mothership) and **jump tuning telemetry**
   (from full jump cores returned to the mothership, §2). The game master adjusts the requirement many times during an
   episode. In the fiction these are the navigators' new discoveries about a viable and safe next path.

The minimum stay is a floor. If the counter is short when it passes, the fleet stays, and the threat keeps rising.

**Moving the date.** An organization can petition the court, at a large price, to move the jump date **later** so it can
put its affairs in order. Bribing court officials for the same end is covert, cheaper and risky. The game master bounds
how far the date can move. Other organizations can pay to oppose a delay, so a delay is a tug of war rather than a
purchase. *Proposed:* an exposed bribe costs prestige and brings sanctions.

**Competing uses of the same resources.** The exotics and materials the jump needs are also wanted by the court as
tribute (an unmet tribute costs prestige) and by organizations to manufacture ships and expand their stations. Exotics
handed to the mothership bestow **prestige**, **blueprint copy rights** and other resources usable for trading,
research, fabrication or once.

## 2. Jump cores

A jump core is the court's **official stake beacon** and the source of the telemetry the jump needs.

**Life cycle.**

1. **Buy.** Organizations buy empty cores from the court for resources.
2. **Stake.** A core fixed on the ground of a planet or moon stakes the organization's claim around it. The claim range
   depends on the core's size class. **Claims cannot overlap: the first staker wins.** Asteroid belts, gas giants and
   open space, where a core cannot be fixed on the ground, are **unclaimable commons**.
3. **Fill.** A core accumulates telemetry while it is **powered**, **fixed on the ground** and **far enough from the
   mothership**. The farther from the mothership, the faster it fills.
4. **Move.** A core can be moved to a new resource spot; its stake moves with it. **Moving does not reset what it has
   accumulated**, and moving it farther from the mothership makes it fill faster.
5. **Return.** A core can be returned before the scramble, and must be returned during it: its telemetry is copied
   into the mothership's navigational computers and finalized. **Only a full core gives telemetry** to the jump counter.
   A core that is not full is worthless as a court progression token; its only use is to move a stake.
6. **Transport.** Bigger cores need specialized logistics, such as cryo chambers, to arrive intact.

**A full core keeps its claim** for as long as it stays in place. Returning it ends the claim.

**What others can see.** A core's location and a coarse fill level are public. The fill level has **four bands**, and
the top band covers both full cores and cores that are not quite full, so a full core cannot be picked out from the
public map. The exact percentage and the time until full are known only to the owning organization.

**Ownership and theft.** An organization can only turn in a core that carries its own name. A stolen core needs its
owner changed by an NPC in a clandestine operation, paid in resources. The organization buys a **package**: the cheaper
packages have a chance of failure, and the most expensive one always succeeds. The fence works only with the physical
core **in hand at the fence's location**.

## 3. Stragglers

A player still in the system when the fleet jumps becomes a **straggler**.

- To leave, a straggler needs a **personal jump** through a jump core. **Any full core will do**, whatever name it
  carries. The jump takes the straggler's person and what they wear, and **destroys the core completely**.
- The straggler's personal ship is lost; they need a new ship when they get back.
- **Cores left behind fill quickly.** A core that is not full still needs power and to stay put, but once the fleet has
  jumped it fills in hours rather than weeks (in the fiction, the core already knows where the fleet went).
- **Where cores are.** Mostly in player installations and in adversary strongholds; rarely anywhere else in the field.
- **Derelict outposts are not friendly.** Their defences are confused and do not tell friend from foe.
- **Arrival.** A straggler arrives aboard the court's mothership, is questioned by law enforcement, and is released.
  The questioning includes a **customs check** of what they carry. Keep it a light design: a short check, not a
  gameplay system of its own.
- **Holdings wait one year.** A straggler's holdings at the fleet are kept for one year; after that they are forfeit.
  Straggling for a year should be next to impossible.

**Deliberate straggling is allowed.** A player can stay behind on purpose to bring back something worth more than the
ship they give up, small enough to carry on their person, and useful in the next system. Side channels hint at what
will be valuable next, so it is a viable, risky strategy, and a metagame of bringing select resources forward.

## 4. Adversaries and cores

Alien and robotic adversaries know what jump cores are and hoard them, wanting to reverse-engineer the fleet's next jump
location. They never succeed. This is why cores are found both in adversary strongholds and in player installations,
and why outposts holding cores draw raids.

## 5. The court

The court is entirely an **NPC function**. Players deal with it only through **petitions**, **shops** (cores, clone
upgrades by prestige level, and other court goods) and **contracts and missions**.

## 6. Related rules from the same session

These belong to other topics but interact with the above:

- **Incapacitation.** An incapacitated player sends a homing beacon. A medic or a medical drone can revive them within
  up to 8 hours, depending on the injuries. If nobody does, or the player chooses to release, their clone activates if
  they have one; otherwise the character dies permanently.
- **Clones** keep skills and progression only as of the last paid backup, and each clone can be used once; a new one
  must be bought. The court releases clone upgrades by personal prestige level. A stranded player who is incapacitated
  may therefore release to a clone instead of straggling, at the cost of the clone and of anything since the backup.
- **Carry-over between episodes.** Players keep skills, licences, reputation, knowledge and personal gear;
  organizations keep their stockpiles. None of it is guaranteed to be useful in the next system.
- **Ships.** Single- and two-seaters are personal property; bigger vessels belong to organizations. A station can take
  only a limited number of ships through a jump and service a finite number at once; manufacturing ships and expanding
  the station need upgrades.

## 7. Open questions

- What a failed fence package does (the core destroyed, the court alerted, ownership left unchanged) and whether the
  original owner is told or can ask the court for a recovery contract.
- Whether a core holds its claim while it is being moved, or whether its old spot is open to other stakers in transit.
- The size classes: how many, their claim ranges and which need cryo transport.
- The distance from the mothership at which a core starts filling, and how fill speed grows with distance.
- What returning a full core earns its organization beyond the jump counter (prestige, rights).
- How far, and how often, the jump date can be moved by petitions.
- What customs does with contraband it finds on a straggler.

## 8. Rejected

- **Telemetry tampering ("poisoned telemetry")**: too complex.
- **Staggered release of the jump date to insiders**: it would leak.
- **Cores fed with exotics to fill**: it would force organizations to pre-invest the exotics the jump and tribute
  compete for. Cores fill with time, power and distance instead.

## 9. Notes for the build

- Claims, core ownership, fill state, the jump counter and the court's ledger are durable shard state (`persistd`,
  D20). Fill is a function of time, power and position, so it can be computed from records rather than simulated tick
  by tick.
- The game master needs tools to set the minimum stay, adjust the resource requirement, announce the date and bound
  petitions.
