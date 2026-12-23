-- PLAN-010. Keep syllable geometry and dictionary decoding in librime.
local local_option = "_autoime_local_segment"
local active_option = "_autoime_segment_session"
local request_property = "autoime_segment_request"
local result_property = "autoime_segment_result"

local function script_phrase(candidate)
  if not candidate then return nil end
  local genuine = candidate:get_genuine()
  if genuine.type == "table" then return nil end
  return genuine:to_phrase(), genuine.type:match("^autoime_(%w+)/")
end

local function readings(env, candidate)
  local phrase, source = script_phrase(candidate)
  if not phrase then return nil end
  local decoder = env.decoders[source or "main"]
  local code = decoder and decoder:decode(phrase.code)
  if not code or #code == 0 then return nil end
  return code
end

local function init_decoders(env)
  local engine, schema = env.engine, env.engine.schema
  env.decoders = {main = Memory(engine, schema, "translator")}
  for _, source in ipairs({"terms", "personal"}) do
    env.decoders[source] = Memory(engine, schema, "autoime_" .. source)
  end
  env.t2s_tried = false
  env.t2s = nil
end

local function simplified(env, text)
  if not env.t2s_tried then
    env.t2s_tried = true
    local ok, conv = pcall(function() return Opencc("t2s.json") end)
    env.t2s = ok and conv or nil
  end
  if env.t2s then
    local ok, out = pcall(function() return env.t2s:convert_text(text) end)
    if ok and out then return out end
  end
  return text
end

local function clean_field(s)
  return (tostring(s or ""):gsub("[%c]", " "))
end

local function close_decoders(env)
  env.pinyin_tr = nil
  for _, memory in pairs(env.decoders) do memory:disconnect() end
end

local translator = {}
function translator.init(env)
  env.native = Component.Translator(env.engine, env.engine.schema,
                                   env.name_space, "script_translator")
end

function translator.func(input, segment, env)
  local result = env.native:query(input, segment)
  if not result then return end
  for candidate in result:iter() do
    local original_type = candidate.type
    candidate:get_genuine().type = env.name_space .. "/" .. original_type
    yield(ShadowCandidate(candidate, original_type, candidate.text, candidate.comment))
  end
end

local filter = {init = init_decoders, fini = close_decoders}

local function is_legacy_de_under_a(env, candidate)
  if candidate.text ~= "的" then return false end
  local genuine = candidate:get_genuine()
  if genuine.type ~= "user_phrase" then return false end
  -- Earlier builds wrote this exact reading using the supplemental table's
  -- syllable IDs. Explicit short codes come from the table translator.
  local code = readings(env, genuine)
  return code and #code == 1 and code[1] == "a"
end

function filter.func(translation, env)
  local context = env.engine.context
  local local_mode = context:get_option(local_option)
  local active = context:get_option(active_option)
  for candidate in translation:iter() do
    if not is_legacy_de_under_a(env, candidate) then
      if not active then
        yield(candidate)
      elseif not local_mode or
          (candidate._end == context.caret_pos and utf8.len(candidate.text) == 1) then
        local code = readings(env, candidate)
        if code and (not local_mode or #code == 1) then yield(candidate) end
      end
    end
  end
end

local processor = {init = init_decoders, fini = close_decoders}

local function count_learning(memory, code, text)
  if memory:user_lookup(code, false) then
    for entry in memory:iter_user() do
      if entry.text == text then return entry.commit_count end
    end
  end
  return nil
end

local function learning_command(env, operation, code, text)
  if operation == "lookup" then
    local count = count_learning(env.decoders.main, code, text)
    return count and tostring(count) or "-"
  end
  if operation ~= "learn" and operation ~= "forget" then return "-" end
  -- A fresh native Memory observes the shared tick written by another session.
  local memory = Memory(env.engine, env.engine.schema, "translator")
  local update = operation == "learn" or count_learning(memory, code, text) ~= nil
  local ok = false
  if update then
    memory:finish_session()
    local entry = DictEntry()
    entry.text = text
    entry.custom_code = code .. " "
    ok = memory:update_userdict(entry, operation == "learn" and 1 or -1, "")
  end
  memory:disconnect()
  return ok and "ok" or "-"
end

local function segment_boundary(context)
  local candidate = context:get_selected_candidate()
  if not script_phrase(candidate) then return nil end

  local input_end = #context.input
  if candidate._end < input_end then
    -- A highlighted prefix can coexist with a complete native candidate.
    -- The prefix alone does not prove that the remainder is pinyin.
    local composition = context.composition
    if composition:empty() then return nil end
    candidate = composition:back():get_candidate_at(0)
    if not script_phrase(candidate) then return nil end
  end
  if candidate._end ~= input_end then return nil end

  local vertices = candidate:spans().vertices
  if #vertices >= 3 and vertices[#vertices] == input_end then
    return vertices[2]
  end
  return nil
end

function processor.func(key, env)
  if key:repr() ~= "Shift+Control+F13" then return 2 end
  local context = env.engine.context
  local request = context:get_property(request_property)
  if request == "ready" then
    context:set_property(result_property, "ok")
    return 1
  end
  local operation, reading, text = request:match("^(%a+)\t([a-z ]+)\t([^\t]+)$")
  if operation then
    context:set_property(result_property, learning_command(env, operation, reading, text))
    return 1
  end
  if request == "boundary" then
    local boundary = segment_boundary(context)
    context:set_property(result_property, boundary and tostring(boundary) or "-")
    return 1
  end

  local composition = context.composition
  -- PLAN-025: read-only cross-page pool slice. Uses menu GetCandidateAt which
  -- prefetches via Prepare without changing page_no, selected_index, or commits.
  local pool_s, pool_c = request:match("^pool:(%d+):(%d+)$")
  if pool_s then
    local lines = {}
    if not composition:empty() then
      local seg = composition:back()
      local first = tonumber(pool_s)
      local last = first + math.min(tonumber(pool_c), 16) - 1
      for idx = first, last do
        local cand = seg:get_candidate_at(idx)
        if not cand then break end
        local genuine = cand:get_genuine() or cand
        local code = readings(env, cand)
        local reading = code and table.concat(code, " ") or ""
        local gtext = genuine.text or cand.text or ""
        local lcount = -1
        if code and #code > 0 then
          local cnt = count_learning(env.decoders.main, reading, gtext)
          if cnt ~= nil then lcount = cnt end
        end
        lines[#lines + 1] = table.concat({
          tostring(idx), tostring(cand._end or -1), tostring(cand._start or 0),
          clean_field(genuine.type), clean_field(cand.type), tostring(lcount),
          clean_field(reading), clean_field(gtext), clean_field(cand.text),
          clean_field(cand.comment)
        }, "\t")
      end
    end
    context:set_property(result_property, "POOL\n" .. table.concat(lines, "\n"))
    return 1
  end

  -- PLAN-025: read-only exact pinyin consistency check for pause predictions.
  -- Queries native script_translator with real read-only segment; never touches userdb.
  local pm_code, pm_text = request:match("^pinyin_match:([a-zA-Z' ]+):([^\r\n]+)$")
  if pm_code then
    local found = false
    local raw_in = context.input or ""
    local input_compact = raw_in:gsub("'", "")
    local pm_compact = (pm_code or ""):gsub("[' ]", "")
    if not composition:empty() and #input_compact > 0 and pm_compact == input_compact and pm_text and #pm_text > 0 then
      pcall(function()
        if not env.pinyin_tr then
          env.pinyin_tr = Component.Translator(env.engine, env.engine.schema, "translator", "script_translator")
        end
        local seg = composition:back()
        local result = env.pinyin_tr:query(input_compact, seg)
        if not result then return end
        local n = 0
        for cand in result:iter() do
          n = n + 1
          if n > 80 then break end
          if cand._end == #input_compact then
            local code = readings(env, cand)
            local rcompact = code and table.concat(code, "") or ""
            if rcompact == input_compact then
              local ct = cand.text or ""
              local g = cand:get_genuine()
              local gt = g and g.text or ct
              if ct == pm_text or gt == pm_text or simplified(env, ct) == pm_text then
                found = true
                return
              end
            end
          end
        end
      end)
    end
    context:set_property(result_property, found and "1" or "0")
    return 1
  end

  local end_index = request:match("^candidate_end:(%d+)$")
  if end_index then
    local candidate = not composition:empty() and
        composition:back():get_candidate_at(tonumber(end_index))
    context:set_property(result_property, candidate and tostring(candidate._end) or "-")
    return 1
  end
  local index = tonumber(request)
  local result = "-"
  if index and not composition:empty() then
    local candidate = composition:back():get_candidate_at(index)
    local code = readings(env, candidate)
    if code then
      result = table.concat({candidate._end, table.concat(code, " "),
                             candidate:get_genuine().text}, "\t")
    end
  end
  context:set_property(result_property, result)
  return 1
end

return {processor = processor, filter = filter, translator = translator}
