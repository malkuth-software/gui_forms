A property's default value as compile-time data, for a `PropertySpec` in a control's property table.

A control family declares each property's table data as one `constexpr`
`PropertySpec`; its `default_value` is a `PropertyDefault`, built with one of
the static functions below. When the property's descriptor is built
(`describe_property`, on first use), `property_default_value` turns it into
the descriptor's `BindingValue`, which designers, `PropertyGrid`, reset
operations and serialization read. It plays the part of Windows Forms'
`DefaultValueAttribute`, as data instead of an attribute. Text and
enumerator names are string literals with static storage; a default with no
literal form (a font, a collection) is made by a function, called once when
the descriptor is built.

Methods
-------
none
    No default at all; the descriptor's default is empty. This is also what
    a default-constructed `PropertyDefault` holds.
null
    The null value of a nullable property.
boolean
    A `bool` default.
signed_integer
    A signed 64-bit integer default.
unsigned_integer
    An unsigned 64-bit integer default.
number
    A `double` default.
text
    A text default, from a string literal. The descriptor gets its own copy.
point
    A `Point` default, in logical units.
size
    A `Size` default, in logical units.
rectangle
    A `Rect` default, in logical units.
insets
    An `Insets` default, in logical units.
color
    A `Color` default.
image
    An `ImageId` default.
enumerator
    An enumeration default: the enumeration's registered type name, the
    enumerator's name and its numeric value, all literals. The descriptor
    holds it as a `PropertyEnumValue`.

See Also
--------
PropertySpec : One property's table data, which holds its default.
PropertyDescriptor : The checked descriptor built from a spec.

Notes
-----
`PropertyDefault`, `PropertySpec` and `describe_property` are declared in
`gui_forms/binding/property_spec/property_spec.hpp`, which the umbrella
header does not include. A spec names only the fields that differ from the
descriptor's defaults, for example
``.default_value = PropertyDefault::unsigned_integer(0U)``.
