-- Online co-op: damage, weapons, ammo, pickups and voices on every PC
-- (CoopNetPlayers.cpp). Only used while an online game is hosted or joined
-- (g_CoopNetRole 1 / 2, set by CoopNetWorld.lua); passes straight through otherwise.
-- The host's game decides: what a client's scripts work out themselves about hits
-- on people is not shown there, the host tells what really happened.
Coop_NP_Version = 1;
g_NPDone = {};
g_NPHit = nil;       -- a hit from the host is being shown
g_NPDead = {};       -- client: killed people whose body has not fallen yet (id -> time)
g_NPDeadN = 0;
g_NPInv = {};        -- host: slot -> what that player's PC was told about their pockets
g_NPBad = {};

function Coop_NP_Err(msg)
	if (g_NPBad[msg]) then return; end
	g_NPBad[msg] = 1;
	Coop_Log("net players: script error: "..tostring(msg));
end

function Coop_NP_N(v)
	if (type(v) ~= "number") then return "-"; end
	return format("%.3f", v);
end

function Coop_NP_V(w)
	if (w == nil or w == "-") then return nil; end
	return tonumber(w);
end

---------------------------------------------------------------------------
-- Damage. Host: every hit that took something is told (called by Coop_OnDamage).
---------------------------------------------------------------------------
function Coop_NP_Hit(rules, hit)
	local t, c = nil, nil;
	if (type(hit) == "table") then t = hit.target; end
	if (type(t) == "table") then c = t.cnt; end
	if (type(c) ~= "table" or type(c.health) ~= "number" or not t.id or type(hit.dir) ~= "table") then return Coop_OnDamageIn(rules, hit); end
	local h0, a0, dmg = c.health, c.armor or 0, hit.damage;
	local r = Coop_OnDamageIn(rules, hit);
	local h1, a1 = c.health, c.armor or 0;
	if (h0 > 0 and (h1 < h0 or a1 < a0)) then
		local sh, kill, mat, f = "-", 0, "-", 0;
		if (type(hit.shooter) == "table" and hit.shooter.id) then sh = hit.shooter.id; end
		if (h1 <= 0) then kill = 1; end
		if (type(hit.target_material) == "table" and hit.target_material.type) then mat = tostring(hit.target_material.type); end
		if (hit.explosion) then f = f + 1; end
		if (hit.falling) then f = f + 2; end
		if (hit.drowning) then f = f + 4; end
		if (hit.fire) then f = f + 8; end
		if (hit.melee) then f = f + 16; end
		local p, s = "", t.id.." "..sh.." "..Coop_NP_N(dmg).." "..kill.." "..Coop_NP_N(hit.ipart).." "..Coop_NP_N(hit.impact_force_mul_final).." "..Coop_NP_N(hit.impact_force_mul_final_torso).." "..mat.." "..f.." "..tostring(hit.damage_type or "-").." "..Coop_NP_N(hit.dir.x).." "..Coop_NP_N(hit.dir.y).." "..Coop_NP_N(hit.dir.z);
		if (type(hit.pos) == "table") then p = " "..Coop_NP_N(hit.pos.x).." "..Coop_NP_N(hit.pos.y).." "..Coop_NP_N(hit.pos.z); end
		Game:CoopNetSend(0, "Hit", s..p);
	end
	return r;
end

function Coop_NP_One() return 1; end

-- Client: shown as the game shows a hit (pain, blood on the screen, where from).
function Coop_NP_ShowHit(t, hit, kill)
	local old = nil;
	if (hit.explosion) then
		old = rawget(t, "IsAffectedByExplosion");
		rawset(t, "IsAffectedByExplosion", Coop_NP_One);
	end
	g_NPHit = 1;
	call(BasicPlayer.Client_OnDamage, { t, hit; n = 2 }, "x", Coop_NP_Err);
	g_NPHit = nil;
	if (hit.explosion) then rawset(t, "IsAffectedByExplosion", old); end
	if (kill) then
		if (not g_NPDead[t.id]) then g_NPDeadN = g_NPDeadN + 1; end
		g_NPDead[t.id] = _time;
	end
end

function Coop_Net_Hit(from, text)
	if (g_CoopNetRole ~= 2) then return; end
	local w = Coop_NW_Words(text);
	local t = System:GetEntity(tonumber(w[1]) or 0);
	if (type(t) ~= "table" or type(t.cnt) ~= "table" or type(t.deathImpuls) ~= "table") then return; end
	local f = tonumber(w[9]) or 0;
	local hit = { target = t, damage = Coop_NP_V(w[3]) or 0, ipart = Coop_NP_V(w[5]) or 0,
		impact_force_mul_final = Coop_NP_V(w[6]), impact_force_mul_final_torso = Coop_NP_V(w[7]),
		dir = { x = Coop_NP_V(w[11]) or 0, y = Coop_NP_V(w[12]) or 0, z = Coop_NP_V(w[13]) or 0 } };
	if (w[2] ~= "-") then hit.shooter = System:GetEntity(tonumber(w[2]) or 0); end
	if (w[8] ~= "-") then hit.target_material = { type = w[8] }; end
	if (w[10] ~= "-") then hit.damage_type = w[10]; end
	if (w[14]) then hit.pos = { x = tonumber(w[14]) or 0, y = tonumber(w[15]) or 0, z = tonumber(w[16]) or 0 }; end
	if (f >= 16) then hit.melee = 1; f = f - 16; end
	if (f >= 8) then hit.fire = 1; f = f - 8; end
	if (f >= 4) then hit.drowning = 1; f = f - 4; end
	if (f >= 2) then hit.falling = 1; f = f - 2; end
	if (f >= 1) then hit.explosion = 1; end
	-- (the second, third ... player of this PC: shake and hit direction in their own view)
	local slot = nil;
	if (type(g_CoopCouchIds) == "table") then slot = g_CoopCouchIds[t.id]; end
	if (slot and Coop_CallAsSlot) then
		Coop_CallAsSlot(t, slot, Coop_NP_ShowHit, { t, hit, w[4] == "1"; n = 3 });
	else
		Coop_NP_ShowHit(t, hit, w[4] == "1");
	end
end

-- Client, every frame: a killed body gets its push once it is limp (the host's game
-- does that in the part of the script only a server runs).
function Coop_NP_Frame()
	if (g_NPDeadN <= 0) then return; end
	local n = 0;
	local gone = {};
	for id, at in g_NPDead do
		local e = System:GetEntity(id);
		if (type(e) ~= "table" or not e.GetState or _time - at > 3 or _time < at) then
			gone[id] = 1;
		elseif (e:GetState() == "Dead") then
			gone[id] = 1;
			local d = e.deathImpuls;
			if (type(d) == "table" and (d.x ~= 0 or d.y ~= 0 or d.z ~= 0)) then
				local dir = { x = d.x, y = d.y, z = d.z };
				NormalizeVector(dir);
				if (dir.z < 0.15 and dir.z > -0.2) then dir.z = 0.15; end
				e:AddImpulse(1, { 0, 0, 0 }, dir, e.deathImpulseTorso or 0);
			end
		else
			n = n + 1;
		end
	end
	for id, v in gone do g_NPDead[id] = nil; end
	g_NPDeadN = n;
end

---------------------------------------------------------------------------
-- Wrapping: when a class's script was loaded, and all known ones at the start.
---------------------------------------------------------------------------
function Coop_NP_Mute(f)
	return Coop_Wrapped(f, function(self, hit)
		if (g_CoopNetRole == 2 and not g_NPHit) then return; end
		return %f(self, hit);
	end);
end

function Coop_NP_WrapSay(f)
	return Coop_Wrapped(f, function(self, phrase, conv)
		if (g_CoopNetRole == 1 and type(phrase) == "table" and phrase.soundFile and type(self) == "table" and self.id) then
			Game:CoopNetSend(0, "Say", self.id.." "..Coop_NP_N(phrase.Volume).." "..Coop_NP_N(phrase.min).." "..Coop_NP_N(phrase.max).." 30 "..phrase.soundFile);
		end
		return %f(self, phrase, conv);
	end);
end

function Coop_NP_PatchBase()
	if (type(BasicPlayer) == "table" and type(BasicPlayer.Client_OnDamage) == "function" and g_NPDone.base ~= BasicPlayer.Client_OnDamage) then
		local old = BasicPlayer.Client_OnDamage;
		BasicPlayer.Client_OnDamage = Coop_NP_Mute(old);
		g_NPDone.base = BasicPlayer.Client_OnDamage;
		if (type(Player) == "table" and type(Player.Client) == "table" and type(Player.Client.Alive) == "table" and Player.Client.Alive.OnDamage == old) then
			Player.Client.Alive.OnDamage = BasicPlayer.Client_OnDamage;
		end
	end
	if (type(BasicAI) == "table" and type(BasicAI.Say) == "function" and g_NPDone.say ~= BasicAI.Say) then
		BasicAI.Say = Coop_NP_WrapSay(BasicAI.Say);
		g_NPDone.say = BasicAI.Say;
	end
end

function Coop_NP_PatchClass(name)
	Coop_NP_PatchBase();
	local c = getglobal(name);
	if (type(c) ~= "table" or g_NPDone[name] == c) then return; end
	g_NPDone[name] = c;
	-- (a class that kept the functions from before)
	if (type(c.Client) == "table" and type(c.Client.Alive) == "table" and type(c.Client.Alive.OnDamage) == "function" and name == "Player" and c.Client.Alive.OnDamage ~= g_NPDone.base) then
		c.Client.Alive.OnDamage = Coop_NP_Mute(c.Client.Alive.OnDamage);
	end
	if (c ~= BasicAI and type(c.Say) == "function" and type(BasicAI) == "table" and c.Say ~= g_NPDone.say and c.SayDialog == nil and c.Readibility) then
		c.Say = Coop_NP_WrapSay(c.Say);
	end
end

function Coop_NP_Start()
	Coop_NP_PatchBase();
	g_NPInv = {};
	g_NPDead = {};
	g_NPDeadN = 0;
end

---------------------------------------------------------------------------
-- Voices of enemies and friends.
---------------------------------------------------------------------------
function Coop_NP_File(text, n)
	-- the rest of the text after n words (a file name may have spaces)
	local s = text;
	for i = 1, n do
		local p = strfind(s, " ", 1, 1);
		if (not p) then return ""; end
		s = strsub(s, p + 1);
	end
	return s;
end

function Coop_Net_Say(from, text)
	if (g_CoopNetRole ~= 2) then return; end
	local w = Coop_NW_Words(text);
	local e = System:GetEntity(tonumber(w[1]) or 0);
	if (type(e) ~= "table" or not e.SayDialog) then return; end
	e:SayDialog(Coop_NP_File(text, 5), Coop_NP_V(w[2]) or 255, Coop_NP_V(w[3]) or 5, Coop_NP_V(w[4]) or 60, SOUND_RADIUS);
end

function Coop_Net_Radio(from, text)
	if (g_CoopNetRole ~= 2) then return; end
	local w = Coop_NW_Words(text);
	local s = Sound:LoadSound(Coop_NP_File(text, 1));
	if (s) then
		Sound:SetSoundVolume(s, Coop_NP_V(w[1]) or 255);
		Sound:PlaySound(s);
		g_NPRadio = s;     -- (kept, or it is gone before it was heard)
	end
end

---------------------------------------------------------------------------
-- Pockets. Host, four times a second: what a player on another PC carries beside
-- what the game itself sends them (health, armor, the weapon in hand and its ammo).
---------------------------------------------------------------------------
function Coop_NP_InvText(p)
	local s = "";
	if (type(p.Ammo) == "table" and type(MaxAmmo) == "table") then
		for kind, m in MaxAmmo do
			local n, where = Coop_AmmoNow(p, kind);
			if (where == "bag" and type(n) == "number") then s = s.."A "..kind.." "..n.." "; end
		end
	end
	if (type(p.WeaponState) == "table") then
		local now, mode = nil, 0;
		if (type(p.cnt.weapon) == "table") then now = p.cnt.weapon.name; mode = p.cnt.firemode or 0; end
		for id, st in p.WeaponState do
			if (type(st) == "table" and type(st.AmmoInClip) == "table" and type(st.Name) == "string") then
				local a, b = st.AmmoInClip[1], st.AmmoInClip[2];
				if (st.Name == now and mode == 0) then a = nil; end
				if (st.Name == now and mode == 1) then b = nil; end
				s = s.."W "..st.Name.." "..tostring(a or "-").." "..tostring(b or "-").." ";
			end
		end
	end
	if (type(p.keycards) == "table") then for k, v in p.keycards do if (v and v ~= 0) then s = s.."K "..k.." "; end end end
	if (type(p.objects) == "table") then for k, v in p.objects do if (v and v ~= 0) then s = s.."O "..k.." "; end end end
	if (type(p.explosives) == "table") then s = s.."X "..Coop_CountExpl(p.explosives).." "; end
	for g, name in Coop_GearNames do if (Coop_HasGear(p, g)) then s = s.."G "..g.." "; end end
	return s;
end

function Coop_NP_Joined(slot)
	g_NPInv[slot] = nil;
	local d = getglobal("game_DifficultyLevel");
	if (d) then Game:CoopNetSend(slot, "Difficulty", tostring(d)); end
end

-- (slot: 2-4, id: their body)
function Coop_NP_Inv(slot, id)
	local p = System:GetEntity(id);
	if (type(p) ~= "table" or type(p.cnt) ~= "table") then return; end
	local s = Coop_NP_InvText(p);
	if (s ~= g_NPInv[slot]) then
		g_NPInv[slot] = s;
		Game:CoopNetSend(slot, "Inv", s);
	end
end

function Coop_Net_Difficulty(from, text)
	if (g_CoopNetRole == 2) then setglobal("game_DifficultyLevel", tonumber(text) or 1); end
end

-- (a weapon the host gave me: its clips and sounds, before it is taken in hand)
function Coop_NP_KnowWeapon(name, id)
	local p = _localplayer;
	if (id) then p = System:GetEntity(id); end
	if (type(p) ~= "table" or type(WeaponClassesEx) ~= "table" or type(WeaponClassesEx[name]) ~= "table") then return; end
	if (type(p.Ammo) ~= "table") then p.Ammo = {}; end
	if (type(p.WeaponState) ~= "table" or type(p.WeaponState[WeaponClassesEx[name].id]) ~= "table") then
		call(BasicPlayer.ScriptInitWeapon, { p, name, 1; n = 3 }, "x", Coop_NP_Err);
	end
end

function Coop_Net_Inv(from, text)
	local p = _localplayer;
	if (g_CoopNetRole ~= 2 or type(p) ~= "table" or type(p.cnt) ~= "table") then return; end
	local w = Coop_NW_Words(text);
	local n, i = getn(w), 1;
	local cards, objs = {}, {};
	if (type(p.Ammo) ~= "table") then p.Ammo = {}; end
	while (i <= n) do
		local k = w[i];
		if (k == "A") then
			p.Ammo[w[i + 1]] = tonumber(w[i + 2]) or 0;
			i = i + 3;
		elseif (k == "W") then
			local def = nil;
			if (type(WeaponClassesEx) == "table") then def = WeaponClassesEx[w[i + 1]]; end
			if (type(def) == "table") then
				if (type(p.WeaponState) ~= "table" or type(p.WeaponState[def.id]) ~= "table") then
					call(BasicPlayer.ScriptInitWeapon, { p, w[i + 1], 1; n = 3 }, "x", Coop_NP_Err);
				end
				local st = nil;
				if (type(p.WeaponState) == "table") then st = p.WeaponState[def.id]; end
				if (type(st) == "table" and type(st.AmmoInClip) == "table") then
					if (w[i + 2] ~= "-") then st.AmmoInClip[1] = tonumber(w[i + 2]) or 0; end
					if (w[i + 3] ~= "-" and st.AmmoInClip[2] ~= nil) then st.AmmoInClip[2] = tonumber(w[i + 3]) or 0; end
				end
			end
			i = i + 4;
		elseif (k == "K") then
			cards[tonumber(w[i + 1]) or w[i + 1]] = 1; i = i + 2;
		elseif (k == "O") then
			objs[tonumber(w[i + 1]) or w[i + 1]] = 1; i = i + 2;
		elseif (k == "X") then
			local e = {};
			for j = 1, tonumber(w[i + 1]) or 0 do e[j] = 1; end
			p.explosives = e;
			i = i + 2;
		elseif (k == "G") then
			Coop_GiveGear(p, w[i + 1]); i = i + 2;
		else
			i = i + 1;
		end
	end
	p.keycards = cards;
	p.objects = objs;
end

---------------------------------------------------------------------------
-- Pickups (found and compared by CoopNetPlayers.cpp).
---------------------------------------------------------------------------
-- Is a class a pickup? (asked once per class)
function Coop_NP_IsPick(name)
	local c = getglobal(name);
	g_NPIs = 0;
	if (type(c) == "table" and type(c.Pick) == "function" and type(c.Server) == "table" and c.LoadGeometry) then g_NPIs = 1; end
end

-- Client: as on the host. st: its state's name, "-" = none (not there at this difficulty).
function Coop_NP_SetPick(id, st)
	local e = System:GetEntity(id);
	if (type(e) ~= "table") then return; end
	if (st == "-") then e:Hide(1); return; end
	if (e.geometry == nil and type(e.Client) == "table" and type(e.Client.OnInit) == "function") then
		-- left out here by another difficulty: made now
		e.Properties.Availability = 0;
		call(e.Client.OnInit, { e; n = 1 }, "x", Coop_NP_Err);
	end
	if (e.GetState and e:GetState() ~= st) then
		if (st == "Picked") then st = "Inactive"; end
		e.sound_played = 1;
		e:GotoState(st);
		if (st == "Inactive") then e:DrawObject(0, 0); end
		e.sound_played = nil;
	end
end
