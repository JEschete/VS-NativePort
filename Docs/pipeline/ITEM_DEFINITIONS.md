# Asset Pipeline: item definitions

[Asset pipeline index](../ASSET_PIPELINE.md)

### 4.12 Native item identities (#499)

`VS.Extract tables <datadir>` imports `MENU\ITEMNAME.BIN` into
`catalogs\items\items.csv`, its schema and `catalogs\items\import\items.json`.
The item converter's version 3 retains optional import numbers and publishes
authoritative name references through the shared native text catalog.

| Column | Contract |
|---|---|
| `id` | Unique semantic definition identity. Native inventories and saves retain this string, not the import number. |
| `legacy_id` | Optional original ITEMNAME/inventory number. Leave the cell empty for a native-only definition. A supplied value must be unique, nonzero, within the original domain and consistent with `kind`. |
| `kind` | Named item kind, independent of whether an import number exists. Unknown kinds are refused. |
| `name` | Native text ID in `text.catalog.en`. Nonempty references must resolve after text layers are merged; an empty value explicitly retains an identity-only definition. |
| `display_name` | Informational label only. It is not a runtime name or an implicit presentation alias. |

Multiple native definitions may have no import number. They do not share a
fabricated zero record, and native catalog references remain bound to their
issuing catalog. Original numeric lookup remains an explicit compatibility
mapping; absent or out-of-domain numbers resolve to no definition.

The existing `catalog-layers.json` compiler merges definitions by ID and validates
the resulting catalog before publishing its SQLite cache. A layer can add, for
example:

```csv
id,legacy_id,kind,name,_op
blade.practice-knife,,blade,text.item.blade.practice-knife.name,add
shield.practice-buckler,,shield,text.item.shield.practice-buckler.name,add
```

The layer must also supply these IDs in its `text\strings.en.json` overlay.
Imported IDs follow `text.item.<original semantic definition ID>.name`;
renaming an authored definition does not silently rename its imported text.
Names preserve native spacing markup rather than the informational label's
normalization. Native text and catalog references have no 24-byte record limit.

Unforced conversion upgrades registered version-1/2 tables, preserving existing
cells, row/column order, labels and authored name references. Missing names are
initialized only through a known original import alias; unmapped identities
remain explicit. The v2 import document retains original name bytes, consumed
text extents and earlier provenance metadata. Exact original reconstruction is
offline-only.

The shared text contributor owns its IDs without replacing save, bestiary or
other contributors, even on a forced item reimport. Existing native font metrics
remain unchanged. Foreign ownership and changed sources are refused by the
publication rules; `--force` authorizes reimport of this converter's own outputs,
not foreign files. Unsupported versions are not silently migrated. Repeated
conversion preserves unchanged outputs.

**Current scope:** identity, native name data, layered compilation and native
inventory/save representation. DataStore validates name references, including
cached rows. Legacy inventory/card export refuses a used item without an import
number before writing records. Room/event import-number maps include only
definitions with an original number; this does not invent an event encoding for
native-only items.

Numeric-only presentation, item-use, equipment and enemy bindings still require
their explicit mapping and refuse unsupported definitions. Their native adoption, name/help rendering, remaining action
consumers and real gameplay acceptance remain #499 work. These data slices do
not establish complete authored-item playability or retire those bridges.
