(business-card)=
# GUI.Forms business card

Every GUI.Forms program can show one business card, drawn by the library
through the {term}`theme engine`: the product, its version, the vendor, a
website, the copyright and the credits. Windows Forms has no counterpart; a
Windows Forms program draws its own About box. The program names its
identity once, then places a card on a page or shows one in the hand:

```cpp
#include <gui_forms/components/business_card/business_card.hpp>

namespace gf = gui_forms;

gf::ProgramIdentity identity{};
identity.product = "Ledger";
identity.version = "2.1";
identity.vendor = "Example Works";
identity.website = "https://example.com";  // https only; empty for no link
gf::set_program_identity(identity);

gf::show_business_card(window);            // in the hand, over the window
```

## Rules

- `set_program_identity` checks the whole record before it replaces the
  previous one: text that is not UTF-8, or a website that is neither empty
  nor an `https://` address, throws `std::invalid_argument` and leaves the
  identity as it was. Empty fields are left off the card. UI thread.
- `show_business_card(window)` shows the card in a modal layer of the window
  itself, so it behaves the same on every host: the window behind is dimmed
  and takes no input until Escape, the card's close mark or a press beside
  it puts the card away. It returns false when the window already shows it.
  `hide_business_card` puts it away. The window capsule's help entry calls
  `show_business_card` by default.
- A `BusinessCard` control placed on a page (an About pane, a help page)
  lies still and rises a little under the pointer; a click, Enter or Space
  asks to open it in the hand.
- In the hand, the card turns in three dimensions when dragged, Left and
  Right turn it over, and its website opens in the user's browser where the
  host reports `open_url` ([Hosts and capabilities](hosts-and-capabilities.md)).
  Reduced motion ends each turn at once.
- `set_business_card_remark_source` names an optional function that writes
  short remarks, which rise and fade around the card while the pointer is
  over it.
- Holding D and pressing the secondary button on the vendor name turns the
  diagnostic overlay on or off ([The counters card](debugging.md#the-counters-card)).

In GUI.Forms Controls or GUI.Forms Graphics, click the blue check mark on the toolbar or choose
**Diagnostics → Gallery help**. Both open the card in the hand. The
[redraw shortcut](debugging.md#redraws-the-invalidation-overlay) on
the check mark works even with the card and the diagnostics panel closed.

## The C ABI

`application.set_program_identity` (`gf_program_identity`) and
`windows.show_business_card` give the same card to a C or C# program
(C ABI 1.5 and later); `diagnostics.set_diagnostic_overlay` and
`toggle_diagnostic_overlay` drive its counters card.

## Where it lives

{src}`include/gui_forms/components/business_card/business_card.hpp`
(`ProgramIdentity`, `BusinessCard`, `show_business_card`); the C slots in
{src}`include/gui_forms/c/gf_abi.h`.

## See also

- [GUI.Forms application and windows](application-and-windows.md)
- [Debugging](debugging.md)
