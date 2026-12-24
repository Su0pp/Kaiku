#pragma once

// Loads the font the interface is made for (Google Sans, data/fonts) if the system does not have it; an installed one
// is used as it is. Phones never have it.
namespace AppFont {
void ensure();
}
