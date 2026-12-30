// Included after decodeImageRgba in GltfMaterials.cpp.
void loadStylizedToon(const nlohmann::json& profile, AssetMaterial& m, const std::string& context) {
    using Toon = azurerender::StylizedToon;
    using Json = nlohmann::json;
    const auto& input = profile.at("stylizedToon");
    const auto fail = [&](const std::string& key) {
        throw std::invalid_argument(context + " stylizedToon: invalid or conflicting " + key);
    };
    if (profile.at("schemaVersion") != 2 || !input.is_object() || !input.contains("schemaVersion")
        || !input.at("schemaVersion").is_number_integer() || input.at("schemaVersion") != 1)
        fail("schemaVersion");
    const std::set<std::string> compatible{"schemaVersion", "class", "features", "stylizedToon",
        "displayTransform", "radianceScale", "materialStencil", "referenceDepthStencil"};
    for (const auto& p : profile.items()) if (!compatible.count(p.key())) fail(p.key());
    const std::set<std::string> classes{"generic", "skin", "face", "fabric", "hair", "metal"};
    if (!classes.count(profile.value("class", std::string()))) fail("class");
    if (profile.contains("features")) {
        if (!profile.at("features").is_array()) fail("features");
        for (const auto& f : profile.at("features"))
            if (f != "geometry-shadow" && f != "sqrt-alpha-shadow") fail("features");
    }
    auto toon = std::make_shared<Toon>();
    auto& t = *toon;
    std::size_t consumed = 1;
    const auto number = [&](const Json& value, const std::string& name, double low, double high) {
        if (!value.is_number()) fail(name);
        const double x = value.get<double>();
        if (!std::isfinite(x) || x < low || x > high) fail(name);
        return static_cast<float>(x);
    };
    const auto toggle = [&](const char* name, auto& out) {
        if (!input.contains(name)) return;
        if (!input.at(name).is_boolean()) fail(name);
        out = input.at(name).get<bool>();
        ++consumed;
    };
    const auto scalar = [&](const std::string& name, float& out, double low = 0, double high = 1) {
        if (!input.contains(name)) return;
        out = number(input.at(name), name, low, high);
        ++consumed;
    };
    const auto color = [&](const std::string& name, Toon::Color& out, double maximum = 1) {
        if (!input.contains(name)) return;
        const auto& v = input.at(name);
        if (!v.is_array() || (v.size() != 3 && v.size() != 4)) fail(name);
        for (unsigned i = 0; i < 3; ++i) out[i] = number(v.at(i), name, 0, maximum);
        out[3] = v.size() == 4 ? number(v.at(3), name, 0, 1) : 1.F;
        ++consumed;
    };
    const auto triple = [&](const char* name, Toon::Triple& out) {
        if (!input.contains(name)) return;
        const auto& v = input.at(name);
        if (!v.is_array() || v.size() != 3) fail(name);
        for (unsigned i = 0; i < 3; ++i) out[i] = number(v.at(i), name, -4096, 4096);
        ++consumed;
    };
    const auto band = [&](const std::string& name, Toon::Band& b) {
        color(name + "Color", b.color);
        scalar(name + "Border", b.border);
        scalar(name + "Blur", b.blur);
        scalar(name + "Receive", b.receive);
    };
    band("shadow", t.shadow);
    t.shadow2nd.receive = t.shadow3rd.receive = t.shadow.receive;
    band("shadow2nd", t.shadow2nd);
    band("shadow3rd", t.shadow3rd);
    scalar("shadowStrength", t.shadowStrength);
    scalar("shadowMainStrength", t.shadowMainStrength);
    toggle("shadowPostAO", t.shadowPostAO);
    if (input.contains("aaStrength")) scalar("aaStrength", t.aaStrength.emplace());
    toggle("receiveLocalShadows", t.receiveLocalShadows);
    toggle("rimBackfaceMask", t.rimBackfaceMask);
    toggle("backlightBackfaceMask", t.backlightBackfaceMask);
    scalar("backfaceForceShadow", t.backfaceForceShadow);
    scalar("shadowEnvStrength", t.shadowEnvStrength);
    scalar("shadowBorderRange", t.shadowBorderRange);
    color("shadowBorderColor", t.shadowBorderColor);
    triple("shadowMaskScale", t.shadowMaskScale);
    triple("shadowMaskBias", t.shadowMaskBias);
    scalar("asUnlit", t.asUnlit);
    scalar("lightMinLimit", t.lightMinLimit, 0, 16);
    scalar("lightMaxLimit", t.lightMaxLimit, 0, 16);
    if (t.lightMinLimit > t.lightMaxLimit) fail("lightMinLimit");
    color("rimColor", t.rimColor, 16);
    color("rimIndirColor", t.rimIndirColor, 16);
    scalar("rimBorder", t.rimBorder);
    scalar("rimBlur", t.rimBlur);
    scalar("rimFresnelPower", t.rimFresnelPower, .001, 128);
    scalar("rimDirStrength", t.rimDirStrength);
    scalar("rimDirRange", t.rimDirRange, -.999, 1);
    scalar("rimIndirRange", t.rimIndirRange, -.999, 1);
    scalar("rimIndirBorder", t.rimIndirBorder);
    scalar("rimIndirBlur", t.rimIndirBlur);
    scalar("rimEnableLighting", t.rimEnableLighting);
    scalar("rimShadowMask", t.rimShadowMask);
    scalar("rimMainStrength", t.rimMainStrength);
    color("rimShadeColor", t.rimShadeColor);
    scalar("rimShadeBorder", t.rimShadeBorder);
    scalar("rimShadeBlur", t.rimShadeBlur);
    scalar("rimShadeFresnelPower", t.rimShadeFresnelPower, .001, 128);
    color("backlightColor", t.backlightColor, 16);
    scalar("backlightBorder", t.backlightBorder);
    scalar("backlightBlur", t.backlightBlur);
    scalar("backlightDirectivity", t.backlightDirectivity, .001, 128);
    scalar("backlightReceiveShadow", t.backlightReceiveShadow);
    scalar("backlightMainStrength", t.backlightMainStrength);
    scalar("backlightViewStrength", t.backlightViewStrength);
    scalar("backlightNormalStrength", t.backlightNormalStrength);
    toggle("matcapEnabled", t.matcapEnabled);
    if (const auto track = input.find("emissionColorTrack"); track != input.end()) {
        using Track = azurerender::ToonEmissionTrack;
        t.emissionColorTrack = std::make_shared<const Track>(Track::read(*track, context));
        ++consumed;
    }
    scalar("matcapEnableLighting", t.matcapEnableLighting);
    scalar("matcapMainStrength", t.matcapMainStrength);
    color("matcapColor", t.matcapColor, 16);
    if (input.contains("matcapBlendMode")) {
        const auto& mode = input.at("matcapBlendMode");
        if (mode == "normal") t.matcapBlendMode = Toon::Blend::Normal;
        else if (mode == "add") t.matcapBlendMode = Toon::Blend::Add;
        else if (mode == "screen") t.matcapBlendMode = Toon::Blend::Screen;
        else if (mode == "multiply") t.matcapBlendMode = Toon::Blend::Multiply;
        else fail("matcapBlendMode");
        ++consumed;
    }
    color("reflectionColor", t.reflectionColor, 16);
    scalar("smoothness", t.smoothness);
    scalar("specularBorder", t.specularBorder);
    scalar("specularBlur", t.specularBlur);
    toggle("specularToon", t.specularToon);
    toggle("applySpecular", t.applySpecular);
    toggle("applyReflection", t.applyReflection);
    color("outlineColor", t.outlineColor);
    scalar("outlineWidth", t.outlineWidth, 0, 8);
    const auto encodings = input.find("textureColorSpaces");
    std::size_t declared = 0;
    if (encodings != input.end()) {
        if (!encodings->is_object() || encodings->empty()) fail("textureColorSpaces");
        ++consumed;
    }
    for (std::size_t i = 0; i < t.textures.size(); ++i) {
        const auto* name = Toon::textureNames[i];
        if (!input.contains(name)) continue;
        const auto& v = input.at(name);
        if (!v.is_number_integer() || v < 0 || v > std::numeric_limits<int>::max()) fail(name);
        t.textures[i] = v.get<int>();
        const auto slot = Toon::firstSlot + i;
        auto& space = m.textureSettings[slot].colorSpace;
        space = Toon::colorSlot(slot) ? "srgb" : "linear";
        if (encodings != input.end() && encodings->contains(name)) {
            const auto& value = encodings->at(name);
            if (value != "linear" && value != "srgb") fail(std::string("textureColorSpaces.") + name);
            space = value.get<std::string>();
            ++declared;
        }
        ++consumed;
    }
    if (encodings != input.end() && declared != encodings->size()) fail("encoding for unbound texture");
    if (consumed != input.size()) fail("unknown field");
    if (t.textures[1] >= 0 && t.outlineWidth == 0) fail("outlineTex requires outlineWidth");
    if (t.textures[6] >= 0 && !input.contains("reflectionColor")) t.reflectionColor[3] = 1;
    if (t.outlineWidth > 0) {
        auto& outline = m.outlineSurface;
        outline.present = true;
        outline.width = t.outlineWidth;
        outline.minimumPixels = 0;
        const auto linear = azurerender::toonLinearColor(t.outlineColor);
        std::copy_n(linear.begin(), 3, outline.color.begin());
    }
    m.stylizedToon = std::move(toon);
}

void decodeToonMaps(const tinygltf::Model& model, AssetMaterial& m, int (&images)[9],
                    const AuthoredImageMips* authored) {
    using Toon = azurerender::StylizedToon;
    azurerender::validateToonSurface(m);
    const auto load = [&](std::size_t slot, auto& pixels, auto& width, auto& height) {
        const auto index = slot - Toon::firstSlot;
        const int texture = m.stylizedToon->textures[index];
        if (texture < 0 && (slot == 3 || (slot == 4 && m.lightmap))) return;
        if (images[slot] >= 0)
            throw std::invalid_argument(m.name + " stylizedToon texture slot conflict: " + Toon::textureNames[index]);
        if (texture < 0) return;
        const auto fail = [&]() {
            throw std::invalid_argument(m.name + " stylizedToon invalid texture: " + Toon::textureNames[index]);
        };
        if (static_cast<std::size_t>(texture) >= model.textures.size()) fail();
        const auto& source = model.textures[static_cast<std::size_t>(texture)];
        if (!source.extensions.empty() || source.source < 0 || static_cast<std::size_t>(source.source) >= model.images.size()) fail();
        auto& settings = m.textureSettings[slot];
        const bool color = settings.colorSpace == "srgb";
        settings.usage = color ? "albedo" : "linear";
        settings.wrapU = settings.wrapV = slot == 5 ? "clamp" : "repeat";
        settings.mipPolicy = "generate";
        images[slot] = source.source;
        pixels = decodeImageRgba(model, source.source, {1, 1, 1, 1}, width, height,
                                 color, authored, &m.authoredMipLevels[slot]);
    };
    load(2, m.metallicRoughnessPixels, m.metallicRoughnessWidth, m.metallicRoughnessHeight);
    load(3, m.specularEmissivePixels, m.specularEmissiveWidth, m.specularEmissiveHeight);
    load(4, m.styleMaskPixels, m.styleMaskWidth, m.styleMaskHeight);
    load(5, m.matcapPixels, m.matcapWidth, m.matcapHeight);
    load(6, m.hairDataPixels, m.hairDataWidth, m.hairDataHeight);
    load(7, m.faceSdf.pixels, m.faceSdf.width, m.faceSdf.height);
    load(8, m.shadowColorLutPixels, m.shadowColorLutWidth, m.shadowColorLutHeight);
}
