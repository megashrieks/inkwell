#pragma once
// Native Select (inkwell ui native-select-demo, -groups, -disabled, -invalid).
#include "example.h"

namespace gallery {

inline constexpr NativeSelectOption kNativeStatus[] = {
    {.value = "", .label = "Select status"}, {.value = "todo", .label = "Todo"},
    {.value = "in-progress", .label = "In Progress"}, {.value = "done", .label = "Done"},
    {.value = "cancelled", .label = "Cancelled"},
};
inline constexpr NativeSelectOption kNativeDepartments[] = {
    {.value = "", .label = "Select department"},
    {.value = "frontend", .label = "Frontend", .group = "Engineering"},
    {.value = "backend", .label = "Backend", .group = "Engineering"},
    {.value = "devops", .label = "DevOps", .group = "Engineering"},
    {.value = "sales-rep", .label = "Sales Rep", .group = "Sales"},
    {.value = "account-manager", .label = "Account Manager", .group = "Sales"},
    {.value = "sales-director", .label = "Sales Director", .group = "Sales"},
    {.value = "support", .label = "Customer Support", .group = "Operations"},
    {.value = "product-manager", .label = "Product Manager", .group = "Operations"},
    {.value = "ops-manager", .label = "Operations Manager", .group = "Operations"},
};
inline constexpr NativeSelectOption kNativeDisabled[] = {
    {.value = "", .label = "Disabled"}, {.value = "apple", .label = "Apple"},
    {.value = "banana", .label = "Banana"}, {.value = "blueberry", .label = "Blueberry"},
};
inline constexpr NativeSelectOption kNativeInvalid[] = {
    {.value = "", .label = "Error state"}, {.value = "apple", .label = "Apple"},
    {.value = "banana", .label = "Banana"}, {.value = "blueberry", .label = "Blueberry"},
};

inline Node* NativeSelectExamples() {
  return div(
      kExampleList,
      example("Demo", NativeSelect({.options = {kNativeStatus, IW_COUNT(kNativeStatus)}, .label = "Status"})),
      example("Groups",
                   NativeSelect({.options = {kNativeDepartments, IW_COUNT(kNativeDepartments)}, .label = "Department"})),
      example("Disabled",
                   NativeSelect({.options = {kNativeDisabled, IW_COUNT(kNativeDisabled)}, .disabled = true, .label = "Fruit"})),
      example("Invalid",
                   NativeSelect({.options = {kNativeInvalid, IW_COUNT(kNativeInvalid)}, .invalid = true, .label = "Fruit"})));
}

}  // namespace gallery
