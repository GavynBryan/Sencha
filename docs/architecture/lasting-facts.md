# Lasting facts

A snapshot carries what replicated entities are. A cosmetic verb carries what
happened once (`docs/gameplay/responses.md`, "Authority and the network"). A
**lasting fact** carries what is so on the authority until it changes, and is not
a component of any entity: a sound its content holds, how far a logic graph has
got.

`NetFactPublisher` is the authority's half and `NetFactStore` every other
machine's (`net/NetLastingFacts.h`).

## How it works

Once a frame, before the snapshot, whoever has facts names each of them in one
pass: a key (its kind and a number), the zone it is in, a version and, when the
version is new, its bytes. A fact that is not named is over.

For each peer the publisher keeps which facts it knows and as of when. It sends
what is new to that peer, longest unchanged first, on the reliable ordered
channel. So:

- **Whoever joins late is told what is so now**, by the same path as everybody
  else, and never what was so before.
- **Nothing is queued.** What does not fit in one frame is told in a later one, as
  it is by then. A fact that changed three times meanwhile is told once.
- **A zone a peer does not hold keeps its facts to itself.** They are over for that
  peer as the zone goes, and told again as it comes
  (`ReplicationRuntime::MayBeToldOf`, the rule snapshots use).
- **What names an entity that will be replicated** and has no name on the wire yet
  waits for one. Peers keep what they were told last.

The receiving machine is told in terms it may not be able to act on yet: an entity
that has not arrived, a zone that is still loading. Each reader keeps trying, since
the fact stays in the store for as long as it is so.

## What travels this way

| `NetFactKind` | Named by | Read by |
|---|---|---|
| `kNetHeldVerbFact`, 1: a cosmetic lease the authority took with `RelayToPeers` | `NetNameHeldVerbs` | `NetHeldVerbPresenter`, which holds the same lease here |
| `kLogicGraphFact`, 2: how far a graph has got | `LogicGraphSystem::NameFacts` | `LogicGraphSystem::Follow` (`docs/gameplay/logic-graphs.md`, "On other machines") |

`NetLastingFacts` knows neither: a kind is a number that whoever has the facts
declares. Another kind is another number in this table, somebody who names its facts
between `BeginPass` and `EndPass` in `PublishContent`, and somebody who reads
`NetFactStore::Of` in `FollowContent` (`app/NetContentPhases.cpp`).

## What is held here because it is held there

`PresentedHolds` takes the lease a fact speaks of, and keeps it as the authority does.

- **Taken again by the same holder, it takes the place of what that holder had.** That is
  what every cosmetic lease does with a second acquire, so a machine that hears of a
  change asks once more and never lets go first. One whose lease updates
  (`SENCHA_UPDATES`) is updated instead, so a held beam moves rather than starts again.
- **What it is on may not be here.** It is taken once that arrives, let go when that
  goes, and taken again when it comes back. Until then it is looked for each frame, and
  `net_status` counts it among those told of but neither shown nor refused. The lease says which of its arguments that is
  (`SENCHA_TARGET`), and the generator refuses a cosmetic lease on an entity that does not.
- **What is refused here is asked for again about once a second**
  (`kRefusedHoldRetryTicks`). The reason may pass by itself: a sound that is still
  loading, every voice in use. Meanwhile nothing is held, and it is counted. A tag this
  build does not have is refused too.
- **It is told of no gravity frame.** What a lease shows falls as what it is on does, which is replicated with a frame
  of its own. So no lease is given one on the authority either (`VerbInvocation::GravityFrame` is null).

## Limits

| Limit | Value | Past it |
|---|---|---|
| One fact (`kNetMaxFactBytes`) | what fits all of the window that facts have, about 9 KB | no peer is told it, and it is over for those who knew it. The rest go on. The host logs when there begins to be one and when there is none left, and `net_status` counts them |
| One value a logic graph holds (`kMostLogicGraphValueBytes`) | 2,048 bytes; a text in it 256 bytes, a list or record 64 values and three deep | the rest of the graph is told and that value is not: conditions on it are not known there. The host logs when there begins to be one and when there is none left, and `net_status` counts them |
| How often one fact is told again (`kNetFactRestSeconds`) | every 0.1 s | told as it is then |
| A peer's reliable window, 32 datagrams | 8 for facts (`kNetFactReliableShare`), beside 16 for cosmetic verbs (`kNetCosmeticReliableShare`) | told in later frames, oldest first, so a fact of many datagrams waits until they all fit and those after it wait for it. The 8 that are left are for zones, cvars and a game's messages. Neither takes the other's while nothing is lost: behind a lost datagram, the facts that did arrive count against cosmetic verbs until it has been sent again |

`net_status` gives the traffic as "fact" and the counts under "holds and graphs".
Naming is work proportional to the facts there are, encoding to those that changed.
