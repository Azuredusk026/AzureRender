local notebookFirst = 1

local function notebookLanguage()
    local saved = self:read_save("room-language")
    if type(saved) == "table" and saved[1] == 1 and notebookTitles[saved[2]] then return saved[2] end
    return 3
end

local function drawNotebookList(pages, selected)
    local language = notebookLanguage()
    self:ui_text("notebook-title", notebookTitles[language])
    self:ui_text("note-new", notebookAdd[language])
    notebookFirst = math.floor((selected - 1) / notebookRows) * notebookRows + 1
    for row = 1, notebookRows do
        local index = notebookFirst + row - 1
        local page = pages[index]
        local id = "notebook-row-" .. row
        self:ui_visible(id, page ~= nil)
        if page then
            self:ui_visible(id .. "-active", selected == index)
            self:ui_text(id .. "-label", page[2])
        end
    end
end

local function clickedNotebookPage()
    for row = 1, notebookRows do
        if self:pressed("notebook-select-" .. row) then return notebookFirst + row - 1 end
    end
end
