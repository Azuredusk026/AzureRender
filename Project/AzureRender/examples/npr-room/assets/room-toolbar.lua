function new_room_toolbar(host)
    local hidden, confirming, wasLocked = false, false, false
    local toolbar = {}
    local labels = {
        ["room-ui-hide-label"] = {"表示を隠す","Hide interface","隐藏界面","隱藏介面","Ocultar interface","인터페이스 숨기기","Скрыть интерфейс"},
        ["room-exit-open-label"] = {"終了","Exit","退出","離開","Sair","종료","Выход"},
        ["room-exit-confirm"] = {"終了","Exit","退出","離開","Sair","종료","Выход"},
        ["room-exit-cancel"] = {"キャンセル","Cancel","取消","取消","Cancelar","취소","Отмена"},
        ["room-exit-title"] = {"部屋を閉じますか？","Exit the room?","退出房间？","離開房間？","Sair do quarto?","방에서 나갈까요?","Выйти из комнаты?"},
        ["room-note-tool-label"] = {"ノート","Notes","笔记","筆記","Notas","노트","Заметки"},
        ["room-note-tool-hint"] = {"ノートを開く","Open notebook","打开笔记","開啟筆記","Abrir notas","노트 열기","Открыть заметки"},
        ["room-todo-tool-label"] = {"タスク","Tasks","待办","待辦","Tarefas","할 일","Задачи"},
        ["room-todo-tool-hint"] = {"タスクを開く","Open task list","打开待办清单","開啟待辦清單","Abrir tarefas","할 일 목록 열기","Открыть список задач"},
    }

    function toolbar:localize(translate)
        for id, values in pairs(labels) do
            host:ui_text(id, translate and translate(values) or values[2])
        end
    end

    local function showRoom(show, focus)
        hidden = not show
        host:ui_visible("room-interface", show)
        host:ui_visible("room-ui-restore", hidden)
        if focus then host:ui_focus(show and "room-ui-hide" or "room-ui-restore") end
    end

    local function confirmExit(show, focus)
        confirming = show
        host:ui_visible("room-exit-dialog", show)
        if focus then host:ui_focus(show and "room-exit-cancel" or "room-exit-open") end
    end

    function toolbar:update(locked)
        if wasLocked ~= locked then
            host:ui_visible("room-toolbar", not locked)
            wasLocked = locked
        end
        if locked then
            if confirming then confirmExit(false, false) end
            if hidden then showRoom(true, false) end
        elseif hidden then
            if host:pressed("room-ui-restore") then showRoom(true, true) end
        elseif confirming then
            if host:pressed("room-exit-cancel") or host:pressed("room-exit-dismiss")
                or host:pressed("room-exit-open") then
                confirmExit(false, true)
            end
        elseif host:pressed("room-ui-hide") then
            showRoom(false, true)
        elseif host:pressed("room-exit-open") then
            confirmExit(true, true)
        end
    end

    return toolbar
end
