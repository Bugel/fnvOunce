// Hand-ported guest-layout leaves (written by the porting session, verified by tools/guestoracle.py --hand).
// Each function is preceded by "// @fnv 0xADDR <name>"; signature (fnvg::Mem m, fnvg::gaddr self, params...)
// with the decomp's parameter order; float results returned as double (ST(0)), rf() at float stores.
#include "fnvg/guest.h"

namespace fnvg::hand {

// @fnv 0x0094db80 size=0x20  NiAlphaProperty::SetTestRef(unsigned char) — byte store at this+0x1a
void NiAlphaProperty_SetTestRef(fnvg::Mem m, fnvg::gaddr self, uint8_t ucRef) {
    m.st<uint8_t>(self + 0x1a, ucRef);
}

}  // namespace fnvg::hand
