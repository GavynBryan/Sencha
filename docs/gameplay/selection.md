# Selection tables

A selection table answers one question: of the options a querier has, which
does it take now? It is the option-level sibling of candidate evaluation
(`docs/spatial/candidates.md`): candidates rank places and entities, a table
ranks courses of action. Neither moves anything. The caller reads the result
and acts through abilities, navigation and verbs.

Code: `engine/include/logic/selection/`, `engine/src/logic/selection/`.
Tests: `test/core/SelectionTableTests.cpp`.

A table is not a file. A decision agent makes one of what its profile lists
(`decision-agent.md`), and other code may fill a `SelectionTableDesc` and bind it.

## What it owns and what it does not

It owns scoring options by weighted response curves, disqualifying them by
requirements, holding the current option through a commitment or a switch
margin, and a seeded pick among near-equal options. It does not run the option,
schedule itself, remember anything between runs, or replicate.

## What it is made of

A `SelectionTableDesc` has the names of the entities it asks about, the querier first, and its
options: each a name, how long it is kept once chosen (`CommitSeconds`) and its considerations.
A run can rule out only the first `kMaxSelectionOptions` of them (`SelectionRunInput::Unavailable`).
Binding does not check that: whoever fills the table keeps the ones it may rule out first, and
keeps each option to `kMaxSelectionConsiderations`, as `TacticTable` does for agents.

A consideration is the part people write: a tactic's needs, an agent's preferences and the
conditions of an exit are each a list of them.

```json
[ { "query": "perception.sees", "entities": { "observer": "querier", "subject": "target" },
    "require": { "expect": true } },
  { "query": "decision.target_distance",
    "score": { "curve": { "shape": "band", "low": 6, "preferred_low": 10, "preferred_high": 22, "high": 30 },
               "weight": 2 } } ]
```

- A consideration asks one authored query (`docs/gameplay/authored-api.md`);
  there is no other way to feed a table. `entities` map the query's Entity
  arguments to table entities, and its first required one is the querier when
  none is named. `arguments` holds its constants, compiled against the query's
  declaration when the table binds; a gameplay tag is written `{ "tag": "<name>" }`,
  as a verb's is. The query must answer Bool, Int or Float.
- Considerations that ask the same query of the same entities with the same
  constants share one question, asked at most once a run and only when a rule
  is reached that needs it.
- A consideration has exactly one of `require` (`min`/`max`, or `expect` for
  0/1) and `score`. A number's `score` has a `curve`, which says what each amount is worth, and a
  `weight`. A yes or no's has the answer that earns the weight, `"score": { "expect": true, "weight": 3 }`,
  and no curve. `ConsiderationScoreProblem` holds that rule, for candidate criteria too, and it is
  checked when the table binds, which is when the query's answer is known. A score of weight 0 is
  checked, then left out. Curves are `math/ResponseCurve.h`, normalized against authored bounds,
  never against the other options.
- A key a consideration does not have is an error with its path. `entities` and `arguments`
  hold the query's own names, which are checked when the table binds.
- A value that cannot be measured (an Unavailable query, an invalid entity)
  disqualifies its option unless `unmeasured.score` is given; that value then
  scores, or passes a requirement.
- An option with no scored considerations scores 1 when it qualifies.

`CompileSelectionConsideration` reads one with no World, and `BindSelectionTable` resolves the
queries and the tags they are asked about, on the owner thread. Whoever binds one binds it again
when the query catalog or the tag vocabulary moves.

## Running

`SelectionRun(queries, table, context, scratch, trace)` is one run of a table, a
pure read on the owner thread. The context carries the entities
in table order, the current option and how long it has held, a mask of
options the caller rules out (one whose execution has nowhere to go, say), and
a seed. An option is weighed the first time something needs to know of it, and a question
is asked once a run, however many options read it. `AskAgain` forgets the answers to the
questions it is given, for a caller that has changed what they depend on.

`Choose(group)` picks from a `SelectionGroup`: consecutive options with a mode and a
margin of their own.
`Qualifies(option)` asks about one alone, as an agent does of an exit. Choosing goes:

1. An option the caller ruled out is disqualified before anything is asked.
   Each other option's requirements run first; the first failure disqualifies it and
   skips the rest of its considerations.
2. A qualified option's score is the weighted mean of what its considerations score,
   summed in authored order.
3. The current option, if it still qualifies, is kept while
   `CurrentSeconds < CommitSeconds`.
4. Otherwise the best option wins, ties to the earlier one, unless the current
   option qualifies and the best does not beat it by `SwitchMargin`.
5. In `PickFromBand` mode, the winner is drawn among qualified options scoring
   at least best minus `BandWidth`, by the smallest `SeededPickKey(seed,
   option)`, the same draw candidate evaluation uses.
6. In `First` mode the first that qualifies wins whatever
   the scores, once rule 3 has let the current option go.

The result names the option, its score, and why it won: `Chosen`,
`Committed` or `WithinMargin`. A context with too few entities, or a
current option the table lacks, is `ContextMissing`. A `SelectionTrace` records
the qualification of each option it weighed, the consideration that disqualified it, and each
consideration's raw value, status and curve output; `DescribeSelectionTrace` puts
it in words by the table's own names (`flank: disqualified by
decision.option_seconds = 0.400`).

Commitment and timing are in seconds the caller measures, so an actor whose
time is dilated measures its own.

## Determinism and authority

A run's result is a pure function of the bound table, the context and the
World as the queries see it. A table belongs wherever its caller has
authority; nothing about a run replicates.
