# Asset Pipeline: item definitions

[Asset pipeline index](../ASSET_PIPELINE.md)

### 4.12 Native item identities (#499)

`VS.Extract tables <datadir>` imports `MENU\ITEMNAME.BIN` into
`catalogs\items\items.csv`, its schema and `catalogs\items\import\items.json`.
The item converter's version 2 separates native identity from an optional
original record number.

| Column | Contract |
|---|---|
| `id` | Unique semantic definition identity. Native inventories and saves retain this string, not the import number. |
| `legacy_id` | Optional original ITEMNAME/inventory number. Leave the cell empty for a native-only definition. A supplied value must be unique, nonzero, within the original domain and consistent with `kind`. |
| `kind` | Named item kind, independent of whether an import number exists. Unknown kinds are refused. |
| `display_name` | Informational label only. It is not a runtime name or an implicit presentation alias. |

Multiple native definitions may have no import number. They do not share a
fabricated zero record, and native catalog references remain bound to their
issuing catalog. Original numeric lookup remains an explicit compatibility
mapping; absent or out-of-domain numbers resolve to no definition.

The existing `catalog-layers.json` compiler merges definitions by ID and validates
the resulting catalog before publishing its SQLite cache. A layer can add, for
example:

```csv
id,legacy_id,kind,_op
blade.practice-knife,,blade,add
shield.practice-buckler,,shield,add
```

Unforced conversion upgrades a registered version-1 schema without rewriting
authored CSV or import provenance. A missing owned schema is restored. Foreign
ownership and changed sources are refused by the existing publication rules;
`--force` authorizes reimport of this converter's own outputs, not foreign files.
An unsupported converter version is not silently migrated. Repeated conversion
preserves unchanged outputs.

**Current scope:** definition identity, layered compilation and native
inventory/save representation. Legacy inventory/card export refuses a used item
without an import number before writing any records. Room/event import-number
maps include only definitions with an original number; this does not invent an
event encoding for native-only items.

Numeric-only presentation, item-use, equipment and enemy bindings still require
their explicit mapping and refuse unsupported definitions. Their native adoption,
runtime names/help, remaining action consumers and real gameplay acceptance
remain #499 work. This identity slice does not establish complete authored-item
playability or retire those remaining bridges.
