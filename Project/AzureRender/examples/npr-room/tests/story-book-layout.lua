local layouts = {
    Book_1 = {"one", "soft"}, Book_2 = {"two", "pile"},
    Book_3 = {"three", "pile"}, Book_4 = {"four"}, Book_5 = {"five", "soft"},
}
local saved, visible, attempts, deny = {}, {}, 0, false
local host = {}
function host:find(id)
    return {set = function(_, kind, field, value)
        assert(kind == "azure.renderable" and field == "visible")
        visible[id] = value
    end}
end
function host:read_save(slot) return saved[slot] end
function host:try_write_save(slot, value)
    assert(slot == "room-book-layout")
    attempts = attempts + 1
    if deny then return false end
    saved[slot] = value
    return true
end
local function row(command, name) return {command = command, arguments = {name}} end
local layout = row("ChangeLayout", "Book_1")
local late = row("ChangeLayout", "Book_3")
local main = {category = 1, commands = {row("WaitForSeconds"), layout, row("Text"), late}}
local tutorial = {category = 18, commands = {layout, row("ChangeLayout", "Pc"), row("Text")}}
local function expect(name)
    local members = {}
    for _, node in ipairs(layouts[name]) do members[node] = true end
    for _, nodes in pairs(layouts) do
        for _, node in ipairs(nodes) do assert(visible[node] == (members[node] or false), node) end
    end
end
local books = new_story_book_layout(host, layouts, "Book_1", "later_01", 1)
expect("Book_1")
local prior = {1, "Book_5"}
saved["room-book-layout"] = prior
books:finish()
expect("Book_5")
books:begin(tutorial, false)
expect("Book_1")
books:effect(row("ChangeLayout", "Pc"))
expect("Book_1")
books:finish()
expect("Book_5")
books:begin(main, true)
expect("Book_1")
books:effect(late)
expect("Book_3")
books:finish()
expect("Book_5")
assert(attempts == 0 and saved["room-book-layout"] == prior)

saved["room-unlocks"] = {1, {"tutorial_01", "later_01"}, {}, {}}
books:begin(main, false)
expect("Book_1")
books:finish()
expect("Book_5")
assert(attempts == 0)
saved["room-unlocks"] = {1, {"tutorial_01"}, {}, {}}
deny = true
books:begin(main, false)
expect("Book_1")
books:finish()
expect("Book_5")
assert(attempts == 1 and saved["room-book-layout"] == prior)
deny = false
books:begin(main, false)
books:effect(layout)
books:effect(late)
expect("Book_3")
books:finish()
expect("Book_1")
assert(attempts == 2 and saved["room-book-layout"][2] == "Book_1")

saved["room-book-layout"] = {2, "Book_5"}
books:begin(main, false)
books:finish()
expect("Book_1")
assert(attempts == 2 and saved["room-book-layout"][1] == 2)

saved["room-book-layout"] = nil
saved["room-unlocks"] = {1, {"tutorial_01"}, {}, {}}
assert(not books:canChoose() and not books:choose("Book_3"))
saved["room-unlocks"] = {2, {"later_01"}, {}, {}}
assert(not books:canChoose() and not books:choose("Book_3"))
saved["room-unlocks"] = {1, {"later_01"}, {}, {}}
assert(books:canChoose() and not books:choose("Book_9"))
for i = 1, 5 do
    local name = "Book_" .. i
    assert(books:choose(name) and books:selection() == name)
    expect(name)
end
deny = true
assert(not books:choose("Book_2") and books:selection() == "Book_5")
expect("Book_5")
deny = false
books:begin(tutorial, true)
assert(not books:choose("Book_4"))
books:finish()
expect("Book_5")
saved["room-book-layout"] = {2, "Book_3"}
assert(not books:canChoose() and not books:choose("Book_4"))
assert(saved["room-book-layout"][1] == 2)

local text, shown, action, locale = {}, {}, nil, 1
function host:ui_text(id, value) text[id] = value end
function host:ui_visible(id, value) shown[id] = value end
function host:pressed(id) return action == id end
local language = {text = function(_, labels) return labels[locale] end}
local menu = new_room_book_menu(host, books, language, {category = {"A", "B"}, locked = {"C", "D"}})
assert(text["books-open"] == "A" and text["books-locked"] == "C")
action = "books-open"
menu:update(false)
assert(shown["books-panel"] and shown["books-locked"] and not shown["books-options"])
menu:close()
assert(not shown["books-panel"])
saved["room-book-layout"] = nil
locale = 2
menu:update(true)
assert(shown["books-options"] and not shown["books-locked"] and text["books-open"] == "B")
assert(text["book-layout-1"] == "✓ 1" and text["books-locked"] == "D")
action = "book-layout-2"
menu:update(false)
assert(text["book-layout-2"] == "✓ 2" and text["book-layout-1"] == "1")
expect("Book_2")
menu:close()
action = "book-layout-3"
menu:update(false)
expect("Book_2")
