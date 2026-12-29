-- Installed in Play only. The ordinary widget implementation still owns
-- dependency tracking. Only scalar data goes into the serializable state.
local create, index, used = ui.state, 0, {}
local values = self.state
local pending = {}
function ui:state(initial, name)
    local key
    if name ~= nil then
        assert(type(name) == "string" and name ~= "", "Expected a non-empty UI state name")
        key = "\001ui.name." .. name
    else
        index = index + 1
        key = "\001ui.slot." .. index
    end
    assert(not used[key], "Duplicate UI state name")
    used[key] = true
    local saved = values[key]
    if saved ~= nil then
        assert(type(initial) == type(saved), "Incompatible UI state type")
        initial = saved
    end
    local cell = create(self, initial)
    if pending and saved ~= nil then pending[#pending + 1] = {cell, saved} end
    local set = cell.set
    values[key] = initial
    function cell:set(value)
        set(self, value)
        values[key] = value
    end
    return cell
end

-- Awake or Start may have reset a restored cell. Reapply it through the
-- ordinary setter so its dependents agree with the merged scalar state.
return function()
    local cells = pending
    pending = nil
    for i = 1, #cells do cells[i][1]:set(cells[i][2]) end
end
