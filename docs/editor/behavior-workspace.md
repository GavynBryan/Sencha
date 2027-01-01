# The Behavior workspace

Kyusu's workspace for what an agent decides with (`editor/decision_editor/`). Designers know it as **Behavior**: that
is its tab's name and nothing else. It opens every `.sdata` that holds a `DecisionProfile`, whatever a game calls its
own type (`HoldsDecisionProfile`, its row in `editor/kyusu/src/app/WorkspaceKinds.cpp`). What a profile means when it
runs is `docs/gameplay/decision-agent.md`.

A profile is an ordinary data document in the session's `DataDocumentStore`. The Data workspace and this one showing
one file edit one document, and everything done here is a step of the shared journal.

## What it shows

**A map of its states** (`boxes-and-arrows.md`). Each state is a box that lists its tactics, and each exit an arrow
with when it is taken, in the words the rest of Kyusu uses: "2: with nothing possible, the time since it knew where
its target was ≥ 4 s". "It" is the agent everywhere in this workspace. The number is its turn, since exits are looked at in order and the first that can be taken
is. What every state has leaves one box, **From any state**, rather than an arrow from every box.

The card is the selected part's own rows, those of the Data workspace's sheet: a state's are its tactics and its exits.
With nothing selected it is the whole profile. A profile of one list of tactics has no states, and no map.

**The situation lab** is on the same card, after the rows of a part that is picked and before those of the whole
profile. What comes of its moment is marked on the map: the state the agent leaves, the exit it takes, and what it then
does. **What If It Is Here** puts the agent of the lab in the selected state.

## What the hands do

| | |
|---|---|
| Click a state or an exit | Selects it |
| Double click an exit | Goes to the state it leads to |
| Escape | Lets go of whatever is held, then of what is selected |

Two explorers: **Behaviors** (A) opens another, and **States** (E) is the whole profile as an outline. Something chosen
there is brought into view.

What is selected stays the same one through undo, redo, a rename and an edit made elsewhere. A state goes by its name,
and an exit, which has none, by all it says. Either is followed to where it was when that is what changed.

## What is wrong, and what may be

What stops a profile from being read is listed as a problem, and choosing the problem shows the part. What is wrong in
a state, or in what every state has, is also told on its box: a mistake inside it, or an exit to a state there is not,
which has no arrow. What is wrong with the whole, such as a start that names no state, is only listed. What the engine would only warn of when the agent runs, such as a state nothing leads to,
is listed as information.

## How it is built

| Part | What it holds |
|---|---|
| `map/DecisionParts` | What a part of a profile is called, found by, and followed to after an edit |
| `map/DecisionStateMap` | A profile as a `BoxMap`, and the marks of a lab's moment on it |
| `DecisionWorkbench` | The open profiles and what is selected, without a window |
| `decision/DecisionLab` | The moment, the trial of it, and the sections that show both |
| `DecisionWorkspace` | These on the screen: a `BoxMapPane`, the card, the explorers and the actions |
