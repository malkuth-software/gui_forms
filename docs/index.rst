.. _gui_forms_docs_mainpage:

#######################
GUI.Forms documentation
#######################

.. toctree::
   :maxdepth: 1
   :hidden:

   User Guide <user/index>
   API reference <api/index>
   Build on GUI.Forms <build-on/index>
   Contributors: build from source <building/index>
   Development <dev/index>
   Release notes <release/index>


GUI.Forms is an MIT-licensed, retained-mode graphical user interface
toolkit for C++20. It includes a software renderer, a text engine, a
declarative form language and native desktop hosts for macOS, Windows
and Linux.

An application should create a control once and change it as the
application changes. The tree itself is dynamic. A document editor can
add a view, move it to a different panel, build a toolbar from the
commands in a plug-in and discard the whole view when the document
closes. GUI.Forms tracks the work each change requires for layout,
painting and input.

A form can be written in XML, built entirely in C++ or extended in code
after it opens. The same stable identifier that names a control in the
form lets an agent find it in a running application. Through the Model
Context Protocol (MCP), an agent can inspect a window, operate a control
with permission and verify the result against the application's state.

GUI.Forms extends the C++ programming model with typed properties,
bindings and commands. Its libraries share a set of programming rules,
STXC, and a common implementation of memory management, threading,
arithmetic and I/O in STXlib. :doc:`Reliability by design
<user/reliability>` explains what this means for an application.

Start with :doc:`your first window <user/first-window>`, compare
:doc:`Windows Forms and GUI.Forms <user/for-windows-forms-developers>`,
or :doc:`inspect a running application <user/mcp>`. To build and test a
GUI.Forms program on your own machines, read :doc:`So you want to build on
GUI.Forms <build-on/index>`.

`Download programs <https://github.com/malkuth-software/gui_forms/releases/latest>`_ ·
`Source code <https://github.com/malkuth-software/gui_forms>`_ ·
`Report an issue <https://github.com/malkuth-software/gui_forms/issues>`_ ·
:doc:`Release notes <release/index>` · :doc:`Roadmap <dev/roadmap>`

.. grid:: 1 1 2 2
    :gutter: 2 3 4 4

    .. grid-item-card::
        :img-top: _static/index-images/getting_started.svg
        :text-align: center

        Getting started
        ^^^

        The GUI.Forms devkit (``gui_forms_devkit``) sets up a machine,
        fetches the prebuilt SDK and builds a first program. Your first
        window then introduces forms, models, themes and event handlers.

        +++

        .. button-ref:: user/get-started
            :expand:
            :color: secondary
            :click-parent:

            Get started

    .. grid-item-card::
        :img-top: _static/index-images/user_guide.svg
        :text-align: center

        User guide
        ^^^

        The user guide explains the key concepts of GUI.Forms: the retained
        tree, update scopes, layout, painting, text, input, threading and
        hosts.

        +++

        .. button-ref:: user/index
            :expand:
            :color: secondary
            :click-parent:

            To the user guide

    .. grid-item-card::
        :img-top: _static/index-images/api.svg
        :text-align: center

        API reference
        ^^^

        The reference describes every stock control and library type: what
        it is for, its constructor, properties, events and methods, with
        examples. It assumes you know the key concepts.

        +++

        .. button-ref:: api/index
            :expand:
            :color: secondary
            :click-parent:

            To the reference guide

    .. grid-item-card::
        :img-top: _static/index-images/contributor.svg
        :text-align: center

        Contributor's guide
        ^^^

        The contributor's guide covers the boundaries the build enforces,
        the house style, tests and evidence.

        +++

        .. button-ref:: dev/index
            :expand:
            :color: secondary
            :click-parent:

            To the contributor's guide

    .. grid-item-card::
        :img-top: _static/index-images/agents.svg
        :text-align: center

        Agents and MCP
        ^^^

        Launched with ``--mcp-shared`` or ``--mcp-fcfs``, every GUI.Forms
        program is an MCP server on a socket only its user account can
        reach (a named pipe on Windows); ``nc -U`` on that socket is a
        complete client. An agent inspects the control tree, operates
        controls with the user's permission and verifies the result in the
        reply.

        +++

        .. button-ref:: user/mcp
            :expand:
            :color: secondary

            The MCP server

        .. button-ref:: user/talk-to-a-program
            :expand:
            :color: secondary

            Talk to a running program
