# Asset Pipeline: seeded learning and unlock cold read (#646)

[Asset pipeline index](../ASSET_PIPELINE.md)

### 4.4.1 Seeded learning and unlock cold read

Python `random.Random("646:learning-unlocks:1").sample` over the rows of `break-art-learning.csv` followed by
`battle-ability-learning.csv` selected these five records. A learning row is immutable content; what it unlocks is
mutable progress, held as a set of semantic action identities and saved by identity in native snapshots. An
action's `legacy_id` is only the memory-card mapping. None of the sampled actions starts unlocked (`actions.csv`
lists 94 of 256 with `starts-unlocked`).

| Record | Values | Unlock, save and edit intent |
|---|---|---|
| `learning.twelfth-battle-ability-choice` | `choice_order` 12; `required_ability_points` 818 | At 818 cumulative ability points the 12th choice opens; the player picks an unlearned chain or defense ability, and that action's identity is unlocked. The row names no action, so edit the threshold here and the offered abilities on the actions. |
| `learning.ignis-wheel` | `heavy-mace`; `third`; `action.ignis-wheel` (legacy 210); 220 kills | When the third heavy-mace tier is next and heavy-mace kills reach 220, `action.ignis-wheel` is unlocked. A native save stores the identity; card export writes action 210. |
| `learning.thunderwave` | `great-sword`; `second`; `action.thunderwave` (legacy 193); 80 kills | Unlocks after the first great-sword art at 80 cumulative kills. Point `action` at another Break Art identity to teach it instead; the category and tier must still agree. |
| `learning.fifteenth-battle-ability-choice` | `choice_order` 15; `required_ability_points` 1805 | The 15th choice opens at 1805 points. The threshold is cumulative, not the cost of this choice. |
| `learning.brimstone-hail` | `crossbow`; `first`; `action.brimstone-hail` (legacy 216); 30 kills | The first crossbow art at 30 kills. An authored action without a `legacy_id` can be named here and is saved natively, but a memory-card export of a save that has learned it is refused before anything is written. |

Learning values are documented in [§4.4](GAMEPLAY_CATALOGS.md#44-native-learning-requirements-499); action fields
in [§4.7](ACTION_HITS_COLD_READ.md#476-seeded-action-definition-cold-read).
