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
| `HeldVerb`: a cosmetic lease the authority took with `RelayToPeers` | `NetNameHeldVerbs` | `NetHeldVerbPresenter`, which holds the same lease here |
| `LogicGraph`: how far a graph has got | `LogicGraphSystem::NameFacts` | `LogicGraphSystem::Follow` (`docs/gameplay/logic-graphs.md`, "On other machines") |

Another kind is another number in `NetFactKind`, somebody who names its facts
between `BeginPass` and `EndPass` in `PublishContent`, and somebody who reads
`NetFactStore::Of` in `FollowContent` (`app/NetContentPhases.cpp`).

## Limits

| Limit | Value | Past it |
|---|---|---|
| One fact (`kNetMaxFactBytes`) | a quarter of the largest reliable message, as a zone's account | no peer is told it, and it is over for those who knew it. The rest go on. The host logs when there begins to be one and when there is none left, and `net_status` counts them |
| How often one fact is told again (`kNetFactRestSeconds`) | every 0.1 s | told as it is then |
| A peer's reliable window | half of it, shared with cosmetic verbs (`kNetContentReliableShare`) | told in later frames; the other half is for zones, cvars and a game's messages |

`net_status` gives the traffic as "fact" and the counts under "holds and graphs".
Naming is work proportional to the facts there are, encoding to those that changed.
