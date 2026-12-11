// SPDX-License-Identifier: BSD-2-Clause-Patent
// Source states used by Samsung process_cc_attach before enabling external VBUS.
STATIC
BOOLEAN
TypecSourceReady (
  IN CONST UINT8 *Function,
  IN CONST UINT8 *LowPower
  )
{
  return (BOOLEAN)((Function[0] >= 3) && (Function[0] <= 7) &&
                   ((Function[3] & BIT5) == 0) &&  // VBUS_CC_Short
                   ((LowPower[0] & BIT3) == 0));  // WATER_DET
}
