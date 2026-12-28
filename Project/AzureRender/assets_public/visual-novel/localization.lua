-- Scene-local string table and typography. The immutable source strings and
-- script data stay in their original language. History resolves its own values.
StoryText = {}

function StoryText.open(story,slot,names)
    local spec = story.localization
    local languages, selected = {}, 1
    local api = {}
    local dictionary = {}
    local previous, languageAtBind, secondsAtBind, speedAtBind, lastCount
    local caption, plain, glyphs
    local rich = story.player.richText
    if spec then
        local pref = self:read_save(slot.."-lang")
        local ids = {}
        assert(#spec.languages>=1 and #spec.languages<=32,"Invalid language count")
        for i,item in ipairs(spec.languages) do
            assert(type(item.id)=="string" and item.id:match("^[%w_-]+$") and not ids[item.id]
                and type(item.name)=="string" and #item.name>0,"Invalid or duplicate locale")
            ids[item.id]=i
            local table
            if item.id~=spec.source then
                table=datasets[item.table]
                assert(table and table.locale==item.id and table.story==story.id and
                       type(table.strings)=="table","Missing or incompatible locale: "..item.id)
            end
            languages[i]={id=item.id,name=item.name,strings=table and table.strings or {}}
        end
        selected=assert(ids[spec.source],"Unknown source language")
        if type(pref)=="table" and pref[1]==1 and pref[2]==story.id then selected=ids[pref[3]] or selected end
        dictionary=languages[selected].strings
    end

    local function label(key,fallback)
        local value=dictionary[key]
        if type(value)=="string" and #value<=65536 then return value end
        return fallback or ""
    end
    api.label=label
    function api.phrase(key,fallback)
        return label("phrase/"..key,(spec and spec.phrases or {})[key] or fallback)
    end
    function api.speaker(node)
        local key=node.speakerActor and "cast/"..node.speakerActor or "speaker/"..node.id
        return label(key,node.speaker)
    end
    function api.chapter(node)
        return label("chapter/"..(node.chapterId or ""),node.chapter)
    end
    function api.apply()
        if not spec then return end
        self:ui_class("vn-title","translated",languages[selected].id~=spec.source)
        for id,value in pairs(spec.labels or {}) do self:ui_text(id,label("ui/"..id,value)) end
        self:ui_text("vn-language-value",languages[selected].name)
    end
    function api.switch(delta)
        selected=1+((selected-1+delta)%#languages)
        dictionary=languages[selected].strings
        api.apply()
        return self:try_write_save(slot.."-lang",{1,story.id,languages[selected].id})
    end

    local function pairsOf(values)
        local fields={}
        for i,k in ipairs(names) do fields[i]={k,values[k]} end
        return fields
    end
    local function format(id,source,fields)
        if not rich then source=source:gsub("%[","[["):gsub("{","{{") end
        local result=self:ui_caption(id,source,fields)
        return result[1],result[2]
    end
    function api.choice(node,choice,index,values)
        local id=choice.id or tostring(index)
        return (format("",label("choice/"..node.id.."/"..id,choice.text),pairsOf(values)))
    end
    function api.transcript(node,point,values)
        return (format("",label("line/"..node.id,node.text),point and point[8] or pairsOf(values)))
    end
    function api.bind(node,values)
        if previous==node and languageAtBind==dictionary and caption==values then return end
        local source=label("line/"..node.id,node.text)
        plain,glyphs=format("vn-text",source,pairsOf(values))
        previous,languageAtBind,caption=node,dictionary,values
        secondsAtBind=nil
        node.glyphs=glyphs
    end
    function api.invalidate()
        previous=nil
    end
    function api.plain() return plain end
    function api.reveal(seconds,speed)
        if secondsAtBind~=seconds or speedAtBind~=speed then
            lastCount=self:ui_reveal("vn-text",seconds,speed)
            secondsAtBind,speedAtBind=seconds,speed
        end
        return lastCount
    end
    return api
end
