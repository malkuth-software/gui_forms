# The 13 value types left on std::optional

Settled (owner, 2026-12-06: "we already solved the optional problem"): the 13 keep `std::optional` as the present design, stated in docs/user/membrane-string.md ("The 13 types that keep std::optional"); `the_13.txt` stays the rewriter's input.

Owner, 2026-11-28: "we can do (b) for now, temporarily. but later, we can do
a, and maybe we can change the variant type. ... I say we fix up the rule and
the 9, and then we think carefully about the 13 because they do cross the ABI
and need correct handling."

The rewriter converts every other optional to `stxlib::Optional`: the types
whose copy cannot throw, the 9 whose copy can throw only through
`std::string` (now copied through STXlib's guarded copy, option (b)), and the
4 move-only types. It leaves the 13 below on `std::optional`, as does any
optional of a type that holds one of them (the check follows fields, bases
and template arguments). They are listed in `the_13.txt`, passed with
`--exclude-value-types`, and each skipped optional appears in the residue as
"excluded until the owner's careful pass".

This note is the input for that pass. Nothing here is decided.

## Words used below

- **(b), the guarded copy.** `stxlib::Optional<T>` copies a `T` whose copy may
  throw by handing it to one guard compiled in STXlib, the same in builds
  with and without exceptions: a failed copy is recorded and the program
  stops (fail fast); `clone()` reports it as an error instead. It is the
  owner's "(b) for now" (STXlib decision 2026-11-28-optional-guarded-copy,
  amended).
- **(a), a declared copy.** The record itself gets a copy constructor and copy
  assignment marked `noexcept` that fail fast on exhaustion (or a
  `FallibleCopy` declaration that reports it). In C++20 any user-declared
  constructor makes a struct stop being an aggregate, so `T{a, b}` and
  `T{.x = a}` stop compiling at every site. The usual way round it is to put
  the throwing members in a small wrapper member that declares the copy, so
  the record stays an aggregate; but the wrapper is a custom type, which is
  what the owner wants to keep few.
- **A variant change.** `BindingValue` is an alias of `std::variant<...>`, so
  (a) cannot be done to it at all: an alias has no constructors to declare.
  Its copy can throw only through the `std::string` and `FontSpec` (string)
  alternatives and the collection/object alternatives. The choices are a
  different variant type whose copy is nothrow by policy (fail fast on
  exhaustion), or alternatives whose copy is nothrow. The membrane rule
  ("the membrane reflects types") rules out swapping the public
  `std::string`/`std::variant` for STXlib types, so any variant change is the
  owner's call, not the rewriter's.

## How the ABI carries these records today

The C ABI never sees a C++ optional. Records cross it in two ways:

1. **Event fields.** `append_field` / `read_field` (src/abi/stable/events/
   abi_event_catalog.hpp, abi_event_fields.hpp) flatten a record into named
   `gf_value` fields. An optional member becomes its value's fields plus an
   "optional" mark (present or absent); there are matching overloads for
   `std::optional<T>` and `stxlib::Optional<T>`, so switching an optional
   member between the two does not change what crosses. The schema text in
   abi_interaction_fields.hpp lists the same fields (`border.color: color
   optional`, ...).
2. **Bespoke conversion.** A few records are copied field by field into C
   structs or tables (property schema, binding rows, custom-control
   properties).

So for every one of the 13, changing the optional type alone leaves the C
ABI unchanged. What needs care is the marshalling code that names
`std::optional<T>` directly (listed per type) and the copy semantics the
ABI relies on when it stores a converted value (event fields keep a
`std::optional<BindingValue> converted` per written field).

## Counts

"optional uses" counts `std::optional<T>` spellings in src and include.
"brace sites" counts `T{` (typed) and `T name{` (named, which also catches
value-initialisation and some function bodies, so it overstates) in
gui_forms + gui_forms_tests. Both are greps, not compiler counts.

| Type | optional uses | typed brace | named brace | ABI files naming it |
|---|---:|---:|---:|---:|
| BindingValue | 232 | 797 + 379 | 38 + 12 | 17 |
| SurfaceMaterial | 27 | 4 + 7 | 36 + 69 | 3 |
| PropertyDescriptor | 19 | 8 + 4 | 17 + 3 | 9 |
| WindowCapture | 13 | 0 + 1 | 6 + 8 | 0 |
| HostImage | 6 | 0 | 25 + 4 | 0 |
| ControlStateRecipes | 2 | 0 | 6 + 0 | 0 |
| MaterialClipPath | 2 | 0 | 2 + 1 | 1 |
| ResolvedTextLayout | 2 | 0 | 10 + 4 | 0 |
| ControlVisualRecipe | 1 | 0 | 9 + 1 | 0 |
| MaterialFillLayer | 1 | 3 + 0 | 6 + 2 | 2 |
| DockWorkspace::CloseRequest | 1 | 0 | 5 + 0 | 0 |
| BindingRow | 1 | 20 + 17 | 5 + 0 | 4 |
| MaskedTextProvider | 1 | 0 | 1 + 1 | 0 |

`BindingValue{...}` sites construct a variant alternative, not an aggregate,
so they are unaffected by (a); they matter only for a variant change.

## Per type

### BindingValue (alias of std::variant)

- **Holds:** monostate, bool, int64, uint64, double, `std::string`, Point,
  Size, Rect, Insets, Color, `FontSpec`, ImageId, PropertyEnumValue,
  PropertyObjectValue, PropertyCollectionValue. Throwing copies come from
  the string, FontSpec and the object/collection alternatives.
- **ABI:** the ABI's general value. Converted to and from `gf_value`
  (kind + payload; text as a borrowed span) by `convert_property_value`
  (abi_custom_control.cpp, abi_custom_controls.cpp, abi_rules.cpp), stored
  as `std::optional<BindingValue> converted` in each written event field
  and read back by `EventFields::written_binding`; documented in gf_abi.h
  (`gf_value_kind`). 17 ABI files name it.
- **(a):** impossible (alias).
- **Variant change:** the real decision. A nothrow-copy variant would let
  all 232 optionals convert at once and most of the other 12 follow (they
  hold BindingValue or vectors of it). The `gf_value` conversion would not
  change shape.

### BindingRow

- **Fields:** `std::string stable_id`, `std::vector<BindingValue> values`,
  `bool editable`.
- **ABI:** event fields `stable_id`, `values` (collection of `gf_value`),
  `editable`, both directions (`append_field`, `read_field`);
  abi_binding_provider.cpp `insert_row`, abi_bindings.cpp `place_records`.
- **(a):** 20 + 17 typed brace sites stop compiling unless the copy goes
  into a wrapper member. Depends on BindingValue anyway.

### PropertyDescriptor

- **Fields:** strings `name`, `category`, `description`,
  `standard_values_provider_name`, `converter_name`, `editor_name`;
  `std::optional<BindingValue> default_value`; flags and enums;
  `std::shared_ptr` enumeration; `std::vector<BindingValue> standard_values`.
- **ABI:** `schema_property_of` (abi_schema.cpp) copies name, kind,
  category, enumeration choices, flags and serialization into
  `SchemaProperty`; abi_schema_recipes.cpp `table_descriptors`; custom
  controls keep one per definition (abi_custom_control.cpp
  `definitions_[i].descriptor`, abi_custom_controls.cpp). The default value
  and standard values cross as `gf_value`.
- **(a):** 8 + 4 typed sites, many designated. Depends on BindingValue.

### SurfaceMaterial

- **Fields:** vectors `fills`, `shadows`, `glows`, `keylines`, `masks`
  (masks hold MaterialFillLayer); `stxlib::Optional` border, corner_radii,
  drop_shadow, reflection; border_edges, corner_radius, colour_filter,
  filter_blur, finish, dither, transform;
  `std::optional<MaterialClipPath> clip_path`.
- **ABI:** event fields (abi_event_catalog.hpp `append_field`, read-only
  direction): fills/shadows/glows/keylines/masks as collections, each
  optional as value fields plus the optional mark, clip_path through
  MaterialClipPath's fields; schema text in abi_interaction_fields.hpp; a
  layout static_assert in abi_controls.cpp.
- **(a):** 4 + 7 typed sites and 36 + 69 named sites (style tables and
  tests build materials field by field). A wrapper around the vectors is
  the only way to keep it an aggregate. Its throwing copies come only from
  `std::vector` members, which the membrane rule keeps.

### MaterialFillLayer

- **Fields:** `std::vector<GradientStop> stops` plus scalars (kind,
  coordinate space, geometry, colour, points, radii, image fields, opacity,
  blend, procedural, finish).
- **ABI:** event fields, one per member (`append_field`); abi_controls.cpp
  builds solid and linear layers from C input.
- **(a):** 3 typed sites. The single vector is the only throwing member.

### MaterialClipPath

- **Fields:** `std::vector` verbs, `std::vector` points, rule.
- **ABI:** event fields `verbs`, `points` (collections), `rule`.
- **(a):** no typed sites; cheap. Converting it alone does not free
  SurfaceMaterial.

### ControlVisualRecipe and ControlStateRecipes

- **Fields:** ControlVisualRecipe holds a SurfaceMaterial plus scalars and
  `stxlib::Optional` members; ControlStateRecipes is a
  `std::array<ControlVisualRecipe, N>`.
- **ABI:** not named in ABI code; they reach it only through
  SurfaceMaterial.
- **(a):** follows SurfaceMaterial; no typed sites of their own.

### WindowCapture

- **Fields:** Size logical_size, double scale, u32 pixel_width,
  u32 pixel_height, `std::vector<std::byte> bgra`.
- **ABI:** does not cross (test and host capture only).
- **(a):** one typed site in tests. Large pixel buffers: a copy of one is
  a real allocation, so fail-fast versus a reported clone matters here.

### HostImage

- **Fields:** width, height, row_bytes, `std::vector<std::byte> pixels`.
- **ABI:** does not cross by name (images cross as ImageId handles).
- **(a):** no typed sites; same buffer concern as WindowCapture.

### ResolvedTextLayout

- **Fields:** FontSpec, sizes, metrics, `std::string primary_family`,
  `std::vector<ResolvedFontRun> runs` (each run holds `std::string family`).
- **ABI:** does not cross.
- **(a):** no typed sites.

### DockWorkspace::CloseRequest (private, nested)

- **Fields:** cause, `std::vector<DockPanelId> documents`, next, asked,
  `std::vector<DockEdit> companions`, `std::vector<DockPanelId>
  closed_tools`.
- **ABI:** does not cross (private to DockWorkspace; DockEdit itself does
  cross, and is one of the 9 converted with the guarded copy).
- **(a):** no typed sites; private, so the cheapest of the 13.

### MaskedTextProvider (class)

- **Fields (private):** `std::string mask_`, MaskCulture, vectors `slots_`
  and `values_`, flags.
- **ABI:** does not cross.
- **(a):** already has a user-declared constructor, so declaring a copy
  costs no aggregate status and no call sites. The cheapest (a) of all.

## A possible order for the careful pass

1. The variant question first: it decides BindingValue, BindingRow and
   PropertyDescriptor (and so most of the ABI-crossing optionals).
2. The private and non-crossing ones by (a): MaskedTextProvider,
   CloseRequest, ResolvedTextLayout, HostImage, WindowCapture.
3. The material family (MaterialClipPath, MaterialFillLayer,
   SurfaceMaterial, ControlVisualRecipe, ControlStateRecipes) together,
   since the vectors are the only throwing members and a wrapper would
   serve all of them.

Removing a type from `the_13.txt` is all the rewriter needs once its copy
is settled.
