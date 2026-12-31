// SPDX-License-Identifier: GPL-2.0-or-later
// The provider of the machine in use. src/machine/dos_vm.h.
#include "machine/dos_vm.h"
namespace DosVm
{
namespace
{
Provider installed;
bool present = false;
} // namespace
void SetProvider(const Provider *provider)
{
    present = provider != nullptr;
    installed = provider ? *provider : Provider();
}
const Provider *Current() { return present ? &installed : nullptr; }
} // namespace DosVm
