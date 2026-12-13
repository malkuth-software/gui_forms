A stand-alone help topic, such as "Make your first picture", that no control holds.

A help topic is a help record declared in code: a title, a markdown body, a
place in the generated help contents and, optionally, a one-line help text
and index keywords. A declaration joins the process's topic list when it is
made and leaves it when it is destroyed, so a topic at namespace scope is
declared for the whole run; the `HelpBookSystem` adds the declared topics to
its contents and to its language template. The text given is the built-in
language's, and a language file translates it by the topic's stable ID, as
it translates a control's help. Windows Forms programs keep such topics in
a compiled HTML Help file opened with `Help.ShowHelp`. Use a
`HelpTopicRecord` table with `HelpBookSystem::add_topics` instead for topics
that should be constant data.

Parameters
----------
stable_id
    The topic's stable ID: the key a language file translates it by and
    the target of a topic link (a markdown link whose destination is the
    ID).
title
    The topic's title in the contents (the record's ``text``).
body
    The topic's help body (the record's ``help``): one markdown string. A
    body that does not parse is reported when the help catalog is compiled.
place
    Where the topic goes in the contents: `HelpPlace::after` a record (as
    its next sibling, after the record's own subtree), `HelpPlace::under` a
    record (as its last child), or `HelpPlace::top` (at the start of the
    top level, for a welcome or home topic). A place whose record has no
    page in the contents falls back to the end of the top level.
help_line : default empty
    One sentence (the record's ``help-line``), shown by What's This, on the
    window's help card and under the topic's contents entry.
keywords : default empty
    Index keywords (the record's ``keywords``): ``;`` separates keywords and
    ``,`` separates a keyword from its subkeyword, as in
    ``"picture; drawing, first"``.

Properties
----------
stable_id
    The topic's stable ID.
title
    The title as declared, in the built-in language.
body
    The help body as declared, in the built-in language.
place
    The `HelpPlace` given at declaration.
help_line
    The one-line help as declared; empty when none was given.
keywords
    The keywords field as declared; empty when none was given.
next
    The topic declared after this one, or null for the last. With `first`
    it walks every declared topic in declaration order.

Methods
-------
first
    The first declared topic, in declaration order, or null when none is
    declared. The pointers stay valid while the topics live.

See Also
--------
HelpBookSystem : Builds the help contents that declared topics join.
HelpBook : Shows a topic's body.

Notes
-----
Topics are made during static initialization or on the UI thread, never
concurrently; the list is not synchronized. A topic cannot be copied or
moved, because the list links to it by address. The constructor checks
nothing: the stable ID's rules are the `StableId` type's, and the body and
keywords are checked when the catalog is compiled.

Examples
--------
Declare a topic that opens the contents, then walk the declared topics:

.. code-block:: cpp

   gf::HelpTopic welcome(gf::StableId("help.welcome"), "Welcome",
                         "Choose **File > New** to start a picture.", gf::HelpPlace::top(),
                         "Where to start.", "start; picture, new");
   std::size_t declared = 0U;
   for (const gf::HelpTopic* topic = gf::HelpTopic::first(); topic != nullptr; topic = (*topic).next()) {
       ++declared;
   }
   // declared counts welcome and every topic declared at namespace scope.
   std::printf("%zu topics\n", declared);
