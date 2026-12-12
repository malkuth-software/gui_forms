The result of loading a message pack, including the selected language and any rejected terms.

A pack can load successfully even when individual terms are rejected.
Inspect `rejections` for those terms. If the whole pack is refused,
`language` identifies the built-in language and `rejections` is empty.
