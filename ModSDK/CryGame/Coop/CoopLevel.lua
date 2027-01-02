-- Far Cry splitscreen co-op: patches for the game's level scripts (Lua 4).
--
-- The game's entity scripts were written for one player: "_localplayer" is
-- player 1, triggers forget who is inside when one player leaves, damage
-- areas hurt player 1 whoever walks in, vehicles switch player 1's controls
-- when anybody drives, enemies only fight back against player 1, and key
-- cards or explosives belong to whoever picked them up.
--
-- This file is built into CryGame.dll (CoopLevelLua.inl, made by
-- tools/coop_lua_to_inl.py). Every wrapper calls the game's own function
-- unchanged when no co-op game is running (g_CoopOn ~= 1), so single player
-- plays exactly as before even after a co-op game in the same session.

Coop_LevelVersion = 1;
if (not g_CoopOn) then g_CoopOn = 0; end
if (not Coop_WrapOf) then Coop_WrapOf = {}; end
if (not Coop_IsWrapper) then Coop_IsWrapper = {}; end

function Coop_Log(s)
	if (Game and Game.CoopTrack) then Game:CoopTrack(s); end
end

-- The co-op player number (1-4) of an entity, nil for anything else.
-- pickups by players 2-4: they have no server slot, and health.lua calls
-- Server:GetServerSlotByEntityId(id):GetId() unchecked (the error stopped the
-- pick), so partners get a stub slot while picking; the tracker logs who picked what.
-- The stub has every method the single-player scripts call on a slot. Up to b198
-- SendText was missing: a partner's explosives or mission item gave an error half
-- way (no level event, the item stayed lying), and the stub stayed in place for the
-- rest of the level, which also stopped the countdown of a charge that partner planted.
Coop_PickSlotStub = {
	SendCommand = function(self, cmd)
		-- "you got binoculars / flashlight / heat goggles" goes to player 1's client
		-- only: a partner used up the item and got nothing. Handed over after the pick
		-- (Coop_PickupAttempt), as with player 1: the item's script asks right after this
		-- whether the player had it already, and then leaves it lying without its level event.
		if (cmd == "GI B") then Coop_PickGear = "B"; elseif (cmd == "GI F") then Coop_PickGear = "F"; elseif (cmd == "GI C") then Coop_PickGear = "C"; end
	end,
	SendText = function(self, msg, lifetime)
		if (not msg) then return; end
		-- (a second player on a joined PC has no connection of their own: this place, too)
		if (Coop_PickSlotFor and Coop_SlotSay(g_CoopSlots[Coop_PickSlotFor], "Msg", tostring(msg))) then return; end
		if (Hud and type(Hud.AddMessage) == "function") then Hud:AddMessage(msg, lifetime); end
	end,
	GetId = function(self) return -1; end,
	GetPlayerId = function(self) return Coop_PickSlotFor or 0; end,
	SetPlayerId = function(self, id) end,
	SetGameState = function(self, state, time) end,
	GetName = function(self)
		local e = nil; if (Coop_PickSlotFor) then e = System:GetEntity(Coop_PickSlotFor); end
		if (type(e) == "table" and e.GetName) then return e:GetName(); end
		return "";
	end,
};
Coop_PickSlotProxy = {
	SendCommand = function(self, cmd)
		Coop_PickSlotStub:SendCommand(cmd);
		return Coop_PickSlotReal:SendCommand(cmd);
	end,
	SendText = function(self, msg, lifetime)
		if (not msg) then return; end
		if (lifetime) then return Coop_PickSlotReal:SendText(msg, lifetime); end
		return Coop_PickSlotReal:SendText(msg);
	end,
	GetId = function(self) return Coop_PickSlotReal:GetId(); end,
	GetPlayerId = function(self) return Coop_PickSlotFor or 0; end,
	SetPlayerId = function(self, id) end,
	SetGameState = function(self, state, time) end,
	GetName = function(self) return Coop_PickSlotReal:GetName(); end,
};
function Coop_PickSlot(srv, id)
	local r = Coop_PickSlotOrig(srv, id);
	if (r == nil and Coop_PickSlotFor == id) then return Coop_PickSlotStub; end
	if (r and Coop_PickSlotFor == id) then
		-- (a player on another PC has a slot: what it says goes there too)
		Coop_PickSlotReal = r;
		return Coop_PickSlotProxy;
	end
	return r;
end
function Coop_PickError(msg)
	if (Coop_PickErrorSaid ~= msg) then
		Coop_PickErrorSaid = msg;
		Coop_Log("pickup: the game's own pickup step fails: "..tostring(msg));
	end
end
-- ", clip 4, spare 10" of one weapon a player carries, for the tracker.
function Coop_ClipText(p, name)
	if (not name or type(p) ~= "table" or not p.cnt or type(p.WeaponState) ~= "table" or type(WeaponClassesEx) ~= "table") then return ""; end
	local def, c = WeaponClassesEx[name], getglobal(name);
	if (type(def) ~= "table" or type(c) ~= "table" or type(c.FireParams) ~= "table" or type(c.FireParams[1]) ~= "table") then return ""; end
	local st = p.WeaponState[def.id];
	if (type(st) ~= "table" or type(st.AmmoInClip) ~= "table" or type(p.Ammo) ~= "table") then return ""; end
	local clip, spare, hand = st.AmmoInClip[1], p.Ammo[c.FireParams[1].AmmoType], "";
	if (type(p.cnt.weapon) == "table" and p.cnt.weapon.name == name) then
		hand = ", in hand";
		if (p.cnt.firemode == 0) then clip = p.cnt.ammo_in_clip; spare = p.cnt.ammo; end
	end
	return ", "..name.." has clip "..tostring(clip)..", spare "..tostring(spare)..hand;
end

function Coop_IsDown(p)
	return type(p) == "table" and p.id and g_CoopDownable and g_CoopDownable[p.id] == 0 and p.cnt and (p.cnt.health or 0) <= 1;
end

function Coop_PickupAttempt(self, collider, entering)
	if (Coop_PickupOrig == nil) then return; end
	-- the weapon a player has just dropped stays down until they stepped away from it
	if (Coop_IsJustDropped(self, collider)) then return; end
	-- a downed player's body takes nothing (a weapon would end up in its hands)
	if (Coop_IsDown(collider)) then return; end
	local st = nil; if (self.GetState) then st = self:GetState(); end
	local s = nil; if (type(collider) == "table") then s = Coop_Slot(collider); end
	local r;
	-- binoculars / flashlight somebody has already (kept from another level, or the team's): the
	-- game leaves them lying without their level event (Training: "go to the camp"), and with
	-- everybody having them nobody could set it off. They are taken all the same.
	local again = nil;
	if (s and g_CoopOn == 1 and collider.cnt and self.Pick and not collider.theVehicle and st == "Active") then
		if (type(PickupBinoculars) == "table" and self.Pick == PickupBinoculars.Pick) then again = "B";
		elseif (type(PickupFlashlight) == "table" and self.Pick == PickupFlashlight.Pick) then again = "F"; end
		if (again and not Coop_HasGear(collider, again)) then again = nil; end
		if (again == "B") then collider.cnt.has_binoculars = 0; elseif (again == "F") then collider.cnt.has_flashlight = 0; end
	end
	local had = nil;
	if (s and g_CoopShareAmmo == 1 and g_CoopOn == 1 and (not g_CoopOwnDrop[self.id])) then had = Coop_AmmoOf(collider); end
	local h0 = nil;
	if (s and g_CoopShareHealth == 1 and g_CoopOn == 1 and collider.cnt) then h0 = collider.cnt.health; end
	if (s and s > 1 and Server and type(Server.GetServerSlotByEntityId) == "function" and Server.GetServerSlotByEntityId ~= Coop_PickSlot) then
		Coop_PickSlotOrig = Server.GetServerSlotByEntityId;
		Coop_PickSlotFor = collider.id;
		Coop_PickGear = nil;
		Server.GetServerSlotByEntityId = Coop_PickSlot;
		-- (an error in the game's script must not leave the stub in place)
		r = call(Coop_PickupOrig, {self, collider, entering; n = 3}, "x", Coop_PickError);
		Server.GetServerSlotByEntityId = Coop_PickSlotOrig;
		Coop_PickSlotFor = nil;
		if (Coop_PickGear) then Coop_GiveGear(collider, Coop_PickGear); Coop_PickGear = nil; end
	else
		r = call(Coop_PickupOrig, {self, collider, entering; n = 3}, "x", Coop_PickError);
	end
	if (again) then Coop_GiveGear(collider, again); end
	if (had) then call(Coop_ShareAmmo, { collider, s, had; n = 3 }, "x", Coop_PickError); end
	if (h0 and collider.cnt.health > h0) then call(Coop_ShareHealth, { self, s; n = 2 }, "x", Coop_PickError); end
	if (Game.CoopTrack and self.GetState and st ~= "Picked" and self:GetState() == "Picked" and type(collider) == "table") then
		local who = tostring(collider.GetName and collider:GetName());
		if (s) then who = "P"..s; end
		Game:CoopTrack(who.." picked up "..tostring(self:GetName()).." (weapon "..tostring(self.weapon)..")"..Coop_ClipText(collider, self.weapon));
	elseif (Game.CoopTrack and s and self.weapon and self.GetState and self:GetState() ~= "Picked" and type(collider) == "table" and collider.cnt) then
		-- a weapon left lying: why (once every 5 s per pickup)
		if ((not self.coop_whyAt) or _time > self.coop_whyAt + 5 or _time < self.coop_whyAt) then
			self.coop_whyAt = _time;
			local why = "only its ammo (full)";
			local ws = nil; if (collider.cnt.GetWeaponsSlots) then ws = collider.cnt:GetWeaponsSlots(); end
			local n, has = 0, nil;
			if (type(ws) == "table") then
				for i, val in ws do
					if (val ~= 0) then
						n = n + 1;
						if (type(val) == "table" and val.name == self.weapon) then has = 1; why = "already has "..self.weapon..", only its ammo"; end
					end
				end
			end
			if (n >= 4 and (not has)) then why = "weapon slots full (4)"; end
			if (collider.theVehicle) then why = "in a vehicle"; end
			if (GameRules and GameRules.IsInteractionPossible and GameRules:IsInteractionPossible(collider, self) == nil) then why = "the game says no interaction"; end
			Game:CoopTrack("P"..s.." at "..tostring(self:GetName()).." ("..tostring(self.weapon).."): not taken, "..why);
		end
	end
	return r;
end

-- Ammo for the whole team (coop_share_ammo): what a player picks up, every
-- teammate gets too, up to what they can carry. Not from a weapon a teammate
-- dropped (dropping and taking it back would make ammo). Armor stays with who
-- takes it, health too unless coop_share_health is on.
g_CoopOwnDrop = {};   -- ids of weapon pickups dropped by a co-op player
function Coop_AmmoNow(p, kind)
	local c = p.cnt;
	local wi = p.weapon_info;
	if (c.weapon and wi and wi.FireMode and type(c.weapon.FireParams) == "table") then
		local fp = c.weapon.FireParams[wi.FireMode + 1];
		if (type(fp) == "table" and fp.AmmoType == kind) then return c.ammo, "hand"; end
	end
	if (GrenadesClasses and c.grenadetype ~= 1 and GrenadesClasses[c.grenadetype] == kind) then return c.numofgrenades, "grenade"; end
	return p.Ammo[kind], "bag";
end
function Coop_AmmoOf(p)
	if (type(p.Ammo) ~= "table" or type(MaxAmmo) ~= "table" or (not p.cnt)) then return nil; end
	local t = {};
	for kind, m in MaxAmmo do t[kind] = Coop_AmmoNow(p, kind); end
	return t;
end
function Coop_ShareAmmo(who, slot, had)
	if (type(who.Ammo) ~= "table" or type(g_CoopSlots) ~= "table") then return; end
	for kind, m in MaxAmmo do
		local n = Coop_AmmoNow(who, kind);
		if (type(n) == "number" and type(had[kind]) == "number" and n > had[kind]) then
			local s = "";
			for id, k in g_CoopSlots do
				local p = System:GetEntity(id);
				if (k ~= slot and type(p) == "table" and p.cnt and p.cnt.health > 0 and type(p.Ammo) == "table") then
					local have, where = Coop_AmmoNow(p, kind);
					if (type(have) == "number" and type(m) == "number" and have < m) then
						local to = have + n - had[kind];
						if (to > m) then to = m; end
						if (where == "hand") then p.cnt.ammo = to; elseif (where == "grenade") then p.cnt.numofgrenades = to; end
						p.Ammo[kind] = to;
						-- empty-handed: ready to throw; else they keep the kind they chose
						if (where == "bag" and p.cnt.grenadetype == 1 and GrenadesClasses and BasicPlayer) then
							for i, g in GrenadesClasses do
								if (g == kind) then BasicPlayer.SelectGrenade(p, kind); end
							end
						end
						s = s.." P"..k.." "..have.." -> "..to;
					end
				end
			end
			if (s ~= "") then Coop_Log("team ammo: P"..slot.." picked up "..(n - had[kind]).." "..kind..", also"..s); end
		end
	end
end

-- A health pack for the whole team (coop_share_health, off by default): every
-- teammate who is up gets what is in it. Not who is down: that takes a revive.
function Coop_ShareHealth(pack, slot)
	if (type(g_CoopSlots) ~= "table" or type(pack.Properties) ~= "table" or type(pack.Properties.Amount) ~= "number") then return; end
	local s = "";
	for id, k in g_CoopSlots do
		local p = System:GetEntity(id);
		local down = g_CoopDownable and g_CoopDownable[id] == 0;
		if (k ~= slot and (not down) and type(p) == "table" and p.cnt and p.cnt.health > 0 and p.cnt.health < p.cnt.max_health) then
			local have = p.cnt.health;
			local to = have + floor(pack.Properties.Amount * p.cnt.max_health / 100);
			if (to > p.cnt.max_health) then to = p.cnt.max_health; end
			p.cnt.health = to;
			s = s.." P"..k.." "..have.." -> "..to;
		end
	end
	if (s ~= "") then Coop_Log("team health: P"..slot.." took "..tostring(pack:GetName())..", also"..s); end
end

-- Kills, downs and revives of each player in this level, shown at the start of the
-- next one (coop_stats).
if (not g_CoopStat) then g_CoopStat = {}; end
function Coop_Stat(slot, what)
	if (not slot) then return; end
	local t = g_CoopStat[slot];
	if (type(t) ~= "table") then t = { kill = 0, down = 0, revive = 0 }; g_CoopStat[slot] = t; end
	t[what] = t[what] + 1;
end
function Coop_StatsEnd()
	for k = 1, 4 do
		local t = g_CoopStat[k];
		if (type(t) ~= "table") then t = { kill = 0, down = 0, revive = 0 }; end
		local s = "";
		if (type(g_CoopSlots) == "table") then
			for id, n in g_CoopSlots do
				if (n == k) then s = "Player "..k..":  "..t.kill.." kills,  "..t.revive.." revives,  "..t.down.." times down"; end
			end
		end
		setglobal("g_CoopStatLine"..k, s);
		if (s ~= "") then Coop_Log("level result: "..s); end
	end
	g_CoopStat = {};
end

-- The HUD's own values that belong to a player, kept per view (CoopRide.cpp,
-- HudStateIn / HudStateOut). Run for every view and frame: no new tables here.
Coop_HudKeys = {
	"curr_health", "curr_armor", "curr_stamina", "curr_healthAlpha", "curr_vehicledamage", "curr_stealth",
	"bBlinkEnergy", "fBlinkEnergyUpdate", "bBlinkArmor", "fBlinkArmorUpdate",
	-- weapon strip: shown for a while after a weapon change, selected weapon
	-- latched from the view's player when it appears
	"weapons_alpha", "curr_weapon", "currnew_weapon", "currpl_weapon",
	-- red hit-direction edges and the hit blur: each player's own
	"dmgfront", "dmgback", "dmgleft", "dmgright", "hitdamagecounter" };
function Coop_HudIn(n, changed, stamina, breath)
	if (not Hud) then return; end
	local h = Hud;
	local s = nil; if (g_CoopHudState) then s = g_CoopHudState[n]; end
	if (s) then
		for i, k in Coop_HudKeys do
			if (s[k] ~= nil) then h[k] = s[k]; end
		end
	end
	-- this player's new hit directions (see CCoopManager::Render)
	local d = 0;
	if (type(g_CoopDmgPending) == "table" and g_CoopDmgPending[n]) then d = g_CoopDmgPending[n]; g_CoopDmgPending[n] = 0; end
	h.dmgindicator = d;
	-- no saved strip state yet for this view: start closed, not with the value
	-- another view left behind
	if ((not s) or s.weapons_alpha == nil) then h.weapons_alpha = 0; end
	if (changed == 1) then h.weapons_alpha = 1; end
	if (stamina >= 0) then h.staminalevel = stamina; h.breathlevel = breath; end
end
function Coop_HudOut(n)
	if (not Hud) then return; end
	if (not g_CoopHudState) then g_CoopHudState = {}; end
	local s = g_CoopHudState[n];
	if (not s) then s = {}; g_CoopHudState[n] = s; end
	local h = Hud;
	for i, k in Coop_HudKeys do s[k] = h[k]; end
end

-- Weapon swap. The game's pickups are updated only while something moves in them
-- (eUT_Physics), and a dropped weapon can be picked up again after 1 s. Standing
-- still on a new weapon and dropping one therefore did nothing, or gave the
-- dropped weapon back. Now the weapon a full player stands at is taken right
-- after the drop, and the dropped one waits until its owner stepped away.
g_CoopSwaps = {};     -- player id -> { at, weapon, before (pickup ids), target, tries }
g_CoopNoPick = {};    -- pickup id -> { p = player id, at }
g_CoopWpnPickups = {};
g_CoopWpnPickupsAt = -100;
Coop_SwapReach = 1.3;

function Coop_IsWeaponPickup(v)
	return type(v) == "table" and type(v.weapon) == "string" and type(v.Pick) == "function" and v.GetState and v.GetPos;
end

function Coop_FindWeaponPickups()
	g_CoopWpnPickups = {};
	g_CoopWpnPickupsAt = _time;
	local list = System:GetEntities();
	if (type(list) ~= "table") then return; end
	for i, v in list do
		if (Coop_IsWeaponPickup(v)) then g_CoopWpnPickups[v.id] = 1; end
	end
end

-- how many weapons a player carries, and their names
function Coop_Weapons(p)
	local n = 0;
	local own = {};
	if (type(p.cnt) ~= "table" and type(p.cnt) ~= "userdata") then return 0, own; end
	if (not p.cnt.GetWeaponsSlots) then return 0, own; end
	local ws = p.cnt:GetWeaponsSlots();
	if (type(ws) == "table") then
		for i, val in ws do
			if (val ~= 0) then
				n = n + 1;
				if (type(val) == "table" and val.name) then own[val.name] = 1; end
			end
		end
	end
	return n, own;
end

function Coop_Dist(a, b)
	local q = a:GetPos();
	local x = q.x; local y = q.y; local z = q.z;
	q = b:GetPos();
	return sqrt((q.x - x) * (q.x - x) + (q.y - y) * (q.y - y)), abs(q.z - z);
end

-- the weapon lying at the player's feet that they do not carry
function Coop_SwapTarget(p, own)
	local best = nil;
	local bd = Coop_SwapReach;
	for id, one in g_CoopWpnPickups do
		local v = System:GetEntity(id);
		if (Coop_IsWeaponPickup(v) and v:GetState() == "Active" and (not own[v.weapon])) then
			local d, dz = Coop_Dist(p, v);
			if (d < bd and dz < 1.5) then best = v; bd = d; end
		end
	end
	return best;
end

-- called just before the game drops the weapon in hand
function Coop_DropBegin(id, slot, weapon)
	local o = g_CoopSwaps[id];
	if (o and o.weapon == weapon and _time >= o.at and _time - o.at < 0.3) then return; end
	local p = System:GetEntity(id);
	if (type(p) ~= "table") then return; end
	Coop_FindWeaponPickups();
	local w = { at = _time, weapon = weapon, slot = slot, before = {}, tries = 0 };
	for pid, one in g_CoopWpnPickups do
		w.before[pid] = 1;
		-- another one of the same kind at their feet is not taken in its place
		local v = System:GetEntity(pid);
		if (Coop_IsWeaponPickup(v) and v.weapon == weapon and Coop_Dist(p, v) < 1.7) then g_CoopNoPick[pid] = { p = id, at = _time }; end
	end
	local n, own = Coop_Weapons(p);
	if (n >= 4) then
		local t = Coop_SwapTarget(p, own);
		if (t) then w.target = t.id; w.want = t.weapon; g_CoopNoPick[t.id] = nil; end
	end
	g_CoopSwaps[id] = w;
end

function Coop_IsJustDropped(pickup, player)
	if (type(player) ~= "table" or (not pickup.weapon) or (not player.id)) then return nil; end
	local b = g_CoopNoPick[pickup.id];
	if (b) then
		if (b.p == player.id) then return 1; end
		return nil;
	end
	local w = g_CoopSwaps[player.id];
	if (w and (not w.dropped) and pickup.weapon == w.weapon and (not w.before[pickup.id])) then
		w.dropped = pickup.id;
		g_CoopOwnDrop[pickup.id] = 1;
		g_CoopNoPick[pickup.id] = { p = player.id, at = _time };
		return 1;
	end
	return nil;
end

-- every 0.25 s
function Coop_SwapTick()
	local now = _time;
	if (type(now) ~= "number") then return; end
	for id, w in g_CoopSwaps do
		local p = System:GetEntity(id);
		if (type(p) ~= "table" or now < w.at or now > w.at + 5) then
			g_CoopSwaps[id] = nil;
		else
			-- which pickup is the dropped weapon
			if (not w.dropped) then
				Coop_FindWeaponPickups();
				for pid, one in g_CoopWpnPickups do
					local v = System:GetEntity(pid);
					if ((not w.before[pid]) and (not w.dropped) and Coop_IsWeaponPickup(v) and v.weapon == w.weapon) then
						local d = Coop_Dist(p, v);
						if (d < 8) then
							w.dropped = pid;
							g_CoopOwnDrop[pid] = 1;
							g_CoopNoPick[pid] = { p = id, at = now };
						end
					end
				end
			end
			if (w.target and (not w.done)) then
				local v = System:GetEntity(w.target);
				local n, own = Coop_Weapons(p);
				if (own[w.want]) then
					w.done = 1;
					Coop_Log("P"..w.slot.." swap: "..w.weapon.." dropped, "..w.want.." taken"..Coop_ClipText(p, w.want));
				elseif (now > w.at + 3 or (not Coop_IsWeaponPickup(v)) or p.theVehicle) then
					w.done = 1;
					Coop_Log("P"..w.slot.." swap: "..w.want.." NOT taken after "..w.tries.." tries ("..n.." weapons carried)");
				elseif (n < 4 and v:GetState() == "Active" and Coop_Dist(p, v) < 2.5) then
					w.tries = w.tries + 1;
					v.hadFullSlots = 1;   -- the game then also puts it in the player's hands
					BasePickup.AttemptPick(v, p, nil);
				end
			end
		end
	end
	for pid, b in g_CoopNoPick do
		local v = System:GetEntity(pid);
		local p = System:GetEntity(b.p);
		if ((not Coop_IsWeaponPickup(v)) or type(p) ~= "table" or now < b.at) then
			g_CoopNoPick[pid] = nil;
		elseif (now > b.at + 1.2) then
			local d, dz = Coop_Dist(p, v);
			if (d > 1.7 or dz > 2) then g_CoopNoPick[pid] = nil; end
		end
	end
	-- the "drop ... take ..." hint, for as long as the player stands there
	g_CoopSwapHint1 = ""; g_CoopSwapHint2 = ""; g_CoopSwapHint3 = ""; g_CoopSwapHint4 = "";
	local slots = g_CoopSlots;
	if (g_CoopOn ~= 1) then
		slots = {};   -- one player left
		if (type(_localplayer) == "table" and _localplayer.id) then slots[_localplayer.id] = 1; end
	end
	if (type(slots) ~= "table") then return; end
	for id, slot in slots do
		local p = System:GetEntity(id);
		if (type(p) == "table" and p.cnt and p.cnt.weapon and (not p.cnt.lock_weapon) and (not p.theVehicle) and (p.cnt.health or 0) > 0) then
			local n, own = Coop_Weapons(p);
			if (n >= 4) then
				if (now > g_CoopWpnPickupsAt + 1 or now < g_CoopWpnPickupsAt) then Coop_FindWeaponPickups(); end
				local t = Coop_SwapTarget(p, own);
				if (t) then
					setglobal("g_CoopSwapHint"..slot, "@PressDropWeapon @"..p.cnt.weapon.name.." @AndPickUp @"..t.weapon);
				end
			end
		end
	end
end

-- Level end, tester: coop_event "levelend" (next level in campaign order) or
-- "levelend:Name" goes on the way a finished level does (StartLevelFade), so the
-- carry-over of all players can be tested without playing the level through.
-- (the order the mission scripts start each other in)
Coop_Order = {
	"training", "carrier", "fort", "pier", "research", "treehouse", "bunker", "steam",
	"regulator", "control", "rebellion", "archive", "cooler", "boat", "catacombs", "river",
	"swamp", "factory", "dam", "volcano" };
function Coop_LevelEnd(arg)
	local lv = strlower(tostring(getglobal("g_LevelName")));
	-- levelend:real = the level's own "mission finished", videos and all
	if (type(arg) == "string" and strsub(arg, 1, 6) == "video:") then
		Coop_Log("story video (tester): "..strsub(arg, 7));
		UI:PlayCutScene(strsub(arg, 7));
		return;
	end
	if (arg == "real") then
		if (type(Mission) == "table" and type(Mission.Event_MissionFinished) ~= "function" and type(Mission.Event_CutScene_FINAL) == "function") then
			Coop_Log("level end (tester): '"..lv.."' -> its own last video and the credits");
			Mission:Event_CutScene_FINAL();
		elseif (type(Mission) == "table" and type(Mission.Event_MissionFinished) == "function") then
			Coop_Log("level end (tester): '"..lv.."' -> its own mission finished");
			Mission:Event_MissionFinished();
		else
			Coop_Log("level end: '"..lv.."' has no Mission:Event_MissionFinished");
		end
		return;
	end
	local nxt = arg;
	if (nxt == nil or nxt == "" or nxt == "next") then
		nxt = nil;
		for i = 1, getn(Coop_Order) do
			if (Coop_Order[i] == lv) then nxt = Coop_Order[i + 1]; end
		end
	end
	if (nxt == nil) then Coop_Log("level end: no level after '"..lv.."' (give levelend:Name)"); return; end
	local msg = nxt;
	if (type(DEFIANT) == "table") then
		for i, t in DEFIANT do
			if (type(t) == "table" and t[1] and strlower(t[1]) == strlower(nxt) and t[2]) then msg = t[1].." "..t[2]; end
		end
	end
	Coop_Log("level end (tester): '"..lv.."' -> StartLevelFade "..msg);
	-- (as Mission:Event_MissionFinished does; Factory's end takes the weapons away)
	if (lv ~= "factory" and type(_localplayer) == "table" and _localplayer.cnt and _localplayer.cnt.SavePlayerElements) then
		_localplayer.cnt:SavePlayerElements();
	end
	Game:SendMessage("StartLevelFade "..msg);
end

---------------------------------------------------------------------------
-- Story videos. A video that cannot be played "finished" while its screen was
-- still coming up: the pause menu opened by itself afterwards, and on Volcano the
-- game was closed in the middle of the last cutscene (crash). Now what follows a
-- video follows at once when there is no video to show.
function Coop_VideoFile(name)
	local loc = UI.szLocalizedCutSceneFolder;
	if (type(loc) == "string") then loc = gsub(loc, "&language&", tostring(getglobal("g_language"))); else loc = ""; end
	local drive = "./";
	if (type(UI.GetCutSceneDrive) == "function") then drive = UI:GetCutSceneDrive() or drive; end
	local files = { drive..loc..name, drive..tostring(UI.szCutSceneFolder)..name };
	for i = 1, 2 do
		if (Game:CoopVideoOk(files[i])) then return files[i]; end
	end
	return nil;
end

function Coop_PlayCutSceneEx(ui, name, msg, page, back, skip)
	local file = nil;
	if (type(name) == "string") then file = Coop_VideoFile(name); end
	if (file or page) then
		Coop_Log("story video: "..tostring(file or name));
		return Coop_PlayCutSceneOrig(ui, name, msg, page, back, skip);
	end
	Coop_Log("story video: "..tostring(name).." cannot be played, going on without it");
	if (type(msg) == "function") then msg();
	elseif (type(msg) == "string" and msg ~= "") then Game:SendMessage(msg); end
end

-- The end of the campaign: asked for here, done at the end of the frame
-- (CCoopManager::EndOfFrame calls the game's own function).
function Coop_FinalEnd()
	Game:CoopEndGame();
end

-- Here and not in CoopNetWorld.lua: that one is only loaded for an online game, so in a
-- splitscreen game one tap ended the video for everybody (487).
function Coop_StopVideo(ui)
	-- A skip is a vote (CoopVote.cpp): it only goes through when everybody agreed
	-- (g_CoopForceStop = 1, set by whoever ends the video for everybody).
	if (g_CoopForceStop ~= 1 and Game.CoopVoteVideo and type(UI.PageCutScenePlayer) == "table" and type(UI.PageCutScenePlayer.GUI) == "table") then
		local playing = UI.PageCutScenePlayer.GUI.CutScene:IsPlaying();
		if (playing and tonumber(playing) ~= 0 and Game:CoopVoteVideo() == 1) then return; end
	end
	if (g_CoopNetRole == 2 and g_NWVideo) then
		local on = UI.PageCutScenePlayer.GUI.CutScene:IsPlaying();
		if (on and tonumber(on) ~= 0) then
			Game:CoopTrack("online: story video "..g_NWVideo.." skipped here, the host is asked");
			Coop_NW_Say("VidSkip", g_NWVideo);
		end
	end
	if (Coop_NW_VideoOver and g_CoopNetRole and g_CoopNetRole ~= 0) then Coop_NW_VideoOver(); end
	return Coop_StopVideoOrig(ui);
end

function Coop_PatchStop()
	if (UI and type(UI.StopCutScene) == "function" and UI.StopCutScene ~= g_CoopStopMine and type(UI.PageCutScenePlayer) == "table") then
		Coop_StopVideoOrig = UI.StopCutScene;
		g_CoopStopMine = Coop_StopVideo;
		UI.StopCutScene = Coop_StopVideo;
		Game:CoopTrack("videos: a skip is a vote now");
	end
end

function Coop_PatchVideos()
	if (Game.CoopVideoOk == nil or Game.CoopEndGame == nil) then return; end
	Coop_PatchStop();
	if (UI and type(UI.PlayCutSceneEx) == "function" and UI.PlayCutSceneEx ~= Coop_PlayCutSceneEx) then
		Coop_PlayCutSceneOrig = UI.PlayCutSceneEx;
		UI.PlayCutSceneEx = Coop_PlayCutSceneEx;
	end
	if (type(VideoSequencer) == "table" and type(VideoSequencer.TerminateGame) == "function" and VideoSequencer.TerminateGame ~= Coop_FinalEnd) then
		Coop_TerminateOrig = VideoSequencer.TerminateGame;
		VideoSequencer.TerminateGame = Coop_FinalEnd;
	end
end

-- Tracker: level changes the game asks for (how a level really ends)
function Coop_SendMessage(g, msg)
	if (g_CoopOn == 1 and type(msg) == "string" and strfind(strlower(msg), "level")) then
		Coop_Log("game message: "..msg.." (level '"..tostring(getglobal("g_LevelName")).."')");
	end
	return Coop_SendMessageOrig(g, msg);
end

-- Tester infinite ammo (coop_test_ammo 1, sent as g_CoopTestAmmo): every
-- co-op player's clip is kept full and some spare ammo kept, four times a second.
function Coop_TestAmmo()
	if (g_CoopTestAmmo ~= 1 or type(g_CoopSlots) ~= "table") then return; end
	for id, slot in g_CoopSlots do
		local e = System:GetEntity(id);
		if (e and type(e.cnt) == "table" and e.cnt.health and e.cnt.health > 0) then
			local fp = e.fireparams;
			if (type(fp) == "table" and fp.AmmoType ~= "Unlimited" and type(fp.bullets_per_clip) == "number" and fp.bullets_per_clip > 0) then
				if (e.cnt.ammo_in_clip and e.cnt.ammo_in_clip < fp.bullets_per_clip) then e.cnt.ammo_in_clip = fp.bullets_per_clip; end
				local spare = fp.bullets_per_clip * 3;
				if (e.cnt.ammo and e.cnt.ammo < spare) then
					e.cnt.ammo = spare;
					if (type(e.Ammo) == "table" and fp.AmmoType) then e.Ammo[fp.AmmoType] = spare; end
				end
			end
		end
	end
end

-- Player 1's screen layers (sniper scope, binoculars, heat vision...) are drawn by
-- the one shared HUD, so they showed in every view. The views of players 2-4
-- (g_CoopHudSlot, set per view by CoopManager) skip them; their own zoom and
-- goggles are drawn per view by the C++ side.
-- Players 2-4 have no layers of their own in the game's scripts: these two say
-- what their view shows (set by CoopManager as each view is drawn).
g_CoopScoped = {};
g_CoopBinocUp = {};
g_CoopScopeState = {};
g_CoopScopeStep = {};
function Coop_SetViewLayers(slot, scope, binoc, step)
	g_CoopScopeStep[slot] = step or 1;
	if (scope == 1) then
		g_CoopScoped[slot] = 1;
	else
		g_CoopScoped[slot] = nil;
		g_CoopScopeState[slot] = nil;
	end
	if (binoc == 1) then g_CoopBinocUp[slot] = 1; else g_CoopBinocUp[slot] = nil; end
end

-- The game's scope picture for the player whose view is being drawn: the weapon's
-- own (sniper rifle, launcher) or the default one (AG36, OICW), at their zoom step.
function Coop_DrawScope(slot)
	local p = _localplayer;
	if (type(p) ~= "table" or (not p.cnt)) then return; end
	local w = p.cnt.weapon;
	if (type(w) ~= "table" or w.NoZoom or w.AimMode) then return; end
	local s = g_CoopScopeState[slot];
	if (not s) then s = {}; g_CoopScopeState[slot] = s; end   -- (zoom sound once)
	local n = g_CoopScopeStep[slot] or 1;
	if (w.ZoomOverlayFunc) then
		w.ZoomOverlayFunc(s, n);
	elseif (DefaultZoomHUD and ZoomView) then
		local mask, steps, step = DefaultZoomHUD.MulMask, ZoomView.ZoomSteps, ZoomView.CurrZoomStep;
		DefaultZoomHUD.MulMask = nil;
		if (type(p.fireparams) == "table") then DefaultZoomHUD.MulMask = p.fireparams.ScopeTexId; end
		ZoomView.ZoomSteps = w.ZoomSteps or { 2, 4, 6 };
		ZoomView.CurrZoomStep = n;
		if (DefaultZoomHUD.MulMask) then DefaultZoomHUD.DrawHUD(s, n); end   -- (without a picture its texts have no place)
		DefaultZoomHUD.MulMask, ZoomView.ZoomSteps, ZoomView.CurrZoomStep = mask, steps, step;
	end
end

-- While the scripts work for players 2-4 (their weapon's turn, their view's HUD),
-- "is the scope / are the binoculars up" is about them, and their reload or swim
-- does not take player 1's scope down.
-- (Also on a joined PC with more than one player, where g_CoopOn is 0.)
function Coop_ViewSlot()
	if ((g_CoopOn == 1 or g_CoopNetRole == 2) and g_CoopLocalSlot and g_CoopLocalSlot > 1) then return g_CoopLocalSlot; end
	return nil;
end
function Coop_OwnLayer(name)
	return name == "WeaponScope" or name == "Binoculars";
end
function Coop_VLIsActive(self, name)
	local slot = Coop_ViewSlot();
	if (slot and Coop_OwnLayer(name)) then
		if (name == "WeaponScope") then return g_CoopScoped[slot]; end
		return g_CoopBinocUp[slot];
	end
	-- player 1's (and a joined PC's own) per-view binoculars: no crosshair in their HUD
	if (name == "Binoculars" and g_CoopHudSlot and g_CoopBinocUp[g_CoopHudSlot]) then return 1; end
	return self.CoopIsActive(self, name);
end
function Coop_VLIsFading(self, name)
	if (Coop_ViewSlot() and Coop_OwnLayer(name)) then return nil; end
	return self.CoopIsFading(self, name);
end
function Coop_VLActivate(self, name)
	if (Coop_ViewSlot() and Coop_OwnLayer(name)) then return; end
	return self.CoopActivate(self, name);
end
function Coop_VLDeactivate(self, name, nofade)
	if (Coop_ViewSlot() and Coop_OwnLayer(name)) then return; end
	return self.CoopDeactivate(self, name, nofade);
end

-- The own player of this PC went down: the game's scope and binoculars come off
-- (going down is not a death to the game's scripts, so they stayed up).
function Coop_DropViewLayers(id)
	Coop_PatchVLayers();
	local v = ClientStuff and ClientStuff.vlayers;
	local p = System:GetEntity(id);
	if (not v or not v.CoopDeactivate or not p) then return; end
	local prev = _localplayer;
	_localplayer = p;
	for i, name in { "WeaponScope", "Binoculars" } do
		if (v.CoopIsActive(v, name) or v.CoopIsFading(v, name)) then v.CoopDeactivate(v, name, 1); end
	end
	_localplayer = prev;
end

function Coop_VLDraw(self)
	local slot = Coop_ViewSlot();
	if (slot) then
		if (g_CoopScoped[slot]) then Coop_DrawScope(slot); end
		return;
	end
	if (Coop_VLDrawOrig) then return Coop_VLDrawOrig(self); end
end
function Coop_PatchVLayers()
	if (ClientStuff and type(ClientStuff.vlayers) == "table" and type(ClientStuff.vlayers.DrawOverlay) == "function"
		and ClientStuff.vlayers.DrawOverlay ~= Coop_VLDraw) then
		Coop_VLDrawOrig = ClientStuff.vlayers.DrawOverlay;
		ClientStuff.vlayers.DrawOverlay = Coop_VLDraw;
		local v = ClientStuff.vlayers;
		if (not v.CoopIsActive) then v.CoopIsActive = v.IsActive; end
		v.IsActive = Coop_VLIsActive;
		if (not v.CoopIsFading) then v.CoopIsFading = v.IsFading; end
		v.IsFading = Coop_VLIsFading;
		if (not v.CoopActivate) then v.CoopActivate = v.ActivateLayer; end
		v.ActivateLayer = Coop_VLActivate;
		if (not v.CoopDeactivate) then v.CoopDeactivate = v.DeactivateLayer; end
		v.DeactivateLayer = Coop_VLDeactivate;
		Coop_Log("screen layers (scope, binoculars) of player 1 drawn in player 1's view only");
	end
end

-- First-person weapon left hidden after a vehicle or glider (build 127: player
-- 1's arms and gun stayed invisible after leaving the glider while scoped).
-- A second after getting out, a player whose weapon is still hidden, with no
-- scope or binoculars up, gets it shown again (logged).
-- Planted charge watch (b146/b147 Catacombs: a charge a partner planted never
-- counted down, cause not seen in the logs). While a charge is armed and its
-- countdown has not moved for 1.5 s, the co-op code runs its countdown step
-- (the game's own armed OnTimer; if that fails, the same steps here).
if (not g_CoopCharges) then g_CoopCharges = {}; end
function Coop_ChargeError(msg)
	if (Coop_ChargeErrorSaid ~= msg) then
		Coop_ChargeErrorSaid = msg;
		Coop_Log("charge: the game's own countdown step fails: "..tostring(msg));
	end
end
function Coop_ChargeWatch()
	local now = _time; if (type(now) ~= "number") then return; end
	for id, w in g_CoopCharges do
		local e = System:GetEntity(id);
		local st = nil;
		if (e and e.GetState) then st = e:GetState(); end
		if (st ~= "armed" or (e.Properties.countdown or 0) < 0) then
			if (st == "detonated" and not w.done) then w.done = 1; end
			g_CoopCharges[id] = nil;
		elseif (now < w.at - 10) then
			w.at = now + 1.5;   -- (time restarted)
		elseif (e.countdown_step ~= w.step) then
			w.step = e.countdown_step; w.at = now + 1.1;
		elseif (now >= w.at) then
			local before = e.countdown_step;
			local f = nil;
			if (type(e.Server) == "table" and type(e.Server.armed) == "table") then f = e.Server.armed.OnTimer; end
			if (type(f) == "function") then call(f, {e}, "x", Coop_ChargeError); end
			if (e:GetState() == "armed" and e.countdown_step == before) then
				if (e.countdown_step <= 0) then
					e:GotoState("detonated");
					e:Event_Explode();
				else
					-- the "N seconds left" text and tick the game's step would have shown
					-- (the game's slot:SendText showed nothing in b150: the HUD message list)
					if (Hud and type(Hud.AddMessage) == "function") then
						local unit = " s"; call(Hud.AddMessage, {Hud, "Charge: "..e.countdown_step..unit}, "x");
						Coop_Log("charge "..e:GetName()..": HUD text "..e.countdown_step.." seconds left");
					end
					if (e.timing_sound and type(e.PlaySound) == "function") then call(e.PlaySound, {e, e.timing_sound}, "x"); end
					e.countdown_step = e.countdown_step - 1;
				end
				Coop_Log("charge "..e:GetName().." countdown stalled: stepped by co-op code ("..tostring(e.countdown_step)..")");
			elseif (e:GetState() == "armed") then
				Coop_Log("charge "..e:GetName().." countdown stalled: game step run by co-op code ("..tostring(e.countdown_step)..")");
			end
			w.step = e.countdown_step; w.at = now + 1.0;
		end
	end
end

if (not g_CoopFpOut) then g_CoopFpOut = {}; end
function Coop_FpWatch()
	if (g_CoopOn ~= 1 or type(g_CoopSlots) ~= "table") then return; end
	local now = _time; if (type(now) ~= "number") then return; end
	for id, slot in g_CoopSlots do
		local e = System:GetEntity(id);
		if (e and type(e.cnt) == "table") then
			if (e.theVehicle) then
				g_CoopFpOut[id] = -1;
			elseif (g_CoopFpOut[id] == -1) then
				g_CoopFpOut[id] = now + 1;
			elseif (g_CoopFpOut[id] and g_CoopFpOut[id] > 0 and now >= g_CoopFpOut[id]) then
				g_CoopFpOut[id] = nil;
				local layers = nil;
				if (slot == 1 and ClientStuff and ClientStuff.vlayers and (ClientStuff.vlayers:IsActive("WeaponScope") or ClientStuff.vlayers:IsActive("Binoculars"))) then layers = 1; end
				if (e.cnt.drawfpweapon ~= 1 and not layers and e.cnt.health and e.cnt.health > 0) then
					e.cnt.drawfpweapon = 1;
					Coop_Log("P"..slot.." got out of a vehicle with the first-person weapon hidden: shown again");
				end
			end
		end
	end
end

function Coop_Slot(e)
	if (g_CoopOn == 1 and type(e) == "table" and e.id and g_CoopSlots) then
		return g_CoopSlots[e.id];
	end
	return nil;
end

function Coop_NoActionMap() end

-- Calls f with the arguments in args (a table with n), with the co-op player
-- e (players 2-4) as the scripts' _localplayer for the call: the game's
-- "is it my player?" checks then accept them. Player 1's controls are not
-- switched meanwhile (Input:SetActionMap does nothing during the call).
function Coop_CallAs(e, f, args)
	return Coop_CallAsSlot(e, Coop_Slot(e), f, args);
end
function Coop_CallAsSlot(e, s, f, args)
	if ((not s) or s == 1 or e == _localplayer or (not _localplayer)) then
		return call(f, args);
	end
	local lp = _localplayer;
	local sam = nil;
	if (type(Input) == "table") then
		sam = Input.SetActionMap;
		if (sam ~= Coop_NoActionMap) then Coop_RealSAM = sam; end
		Input.SetActionMap = Coop_NoActionMap;
	end
	-- music follows player 1: a partner in a vehicle does not switch the theme
	local smt = nil;
	local smr = nil;
	if (type(Sound) == "table") then
		smt = Sound.SetMusicTheme;
		smr = Sound.ResetMusicThemeOverride;
		if (smt ~= Coop_NoActionMap) then Coop_RealSMT = smt; Coop_RealSMR = smr; end
		Sound.SetMusicTheme = Coop_NoActionMap;
		Sound.ResetMusicThemeOverride = Coop_NoActionMap;
	end
	local lab = nil;
	local di = nil;
	if (type(Hud) == "table") then
		lab = Hud.label;
		Hud.label = nil;      -- (theirs is told apart from player 1's, also when it says the same)
		di = Hud.dmgindicator;
		Hud.dmgindicator = 0;
	end
	_localplayer = e;
	local r1, r2, r3 = call(f, args, "x");
	_localplayer = lp;
	-- hit directions shown for them go to their own view (CCoopManager::HudStateIn)
	if (type(Hud) == "table") then
		local d = Hud.dmgindicator;
		if (d and d ~= 0) then
			if (type(g_CoopDmgPending) ~= "table") then g_CoopDmgPending = {}; end
			local o = g_CoopDmgPending[s];
			if (not o) then o = 0; end
			if (bor) then g_CoopDmgPending[s] = bor(o, d); else g_CoopDmgPending[s] = d; end
		end
		Hud.dmgindicator = di;
	end
	if (sam) then Input.SetActionMap = sam; end
	if (smt) then Sound.SetMusicTheme = smt; end
	if (smr) then Sound.ResetMusicThemeOverride = smr; end
	-- a "Press USE ..." text set for them goes to their view only
	if (type(Hud) == "table") then
		if (Hud.label) then
			setglobal("g_CoopLabelText"..s, Hud.label);
			setglobal("g_CoopLabelTime"..s, _time);
		end
		Hud.label = lab;      -- (both stand at the same car: player 1's own text stays)
	end
	return r1, r2, r3;
end

-- What the level itself does when players 2-4 set something off (its events,
-- messages, cutscenes, "mission finished") runs as player 1, as in single
-- player: the level scripts use _localplayer for the team's one player. Moving
-- the player for a cutscene moved the partner, and a level ended by a partner
-- saved the partner's weapons as player 1's.
function Coop_P1()
	if (g_CoopOn ~= 1 or type(g_CoopSlots) ~= "table") then return nil; end
	for id, slot in g_CoopSlots do
		if (slot == 1) then
			local e = System:GetEntity(id);
			if (type(e) == "table") then return e; end
		end
	end
	return nil;
end

function Coop_AsP1(f, args)
	local lp = _localplayer;
	local p1 = nil;
	if (g_CoopOn == 1 and type(lp) == "table" and Coop_Slot(lp) and Coop_Slot(lp) ~= 1) then p1 = Coop_P1(); end
	if (not p1) then return call(f, args); end
	local sam = nil; local smt = nil; local smr = nil;
	if (type(Input) == "table" and Input.SetActionMap == Coop_NoActionMap and Coop_RealSAM) then
		sam = 1; Input.SetActionMap = Coop_RealSAM;
	end
	if (type(Sound) == "table" and Sound.SetMusicTheme == Coop_NoActionMap and Coop_RealSMT) then
		smt = 1; Sound.SetMusicTheme = Coop_RealSMT; Sound.ResetMusicThemeOverride = Coop_RealSMR;
	end
	_localplayer = p1;
	local r1 = call(f, args, "x");
	_localplayer = lp;
	if (sam) then Input.SetActionMap = Coop_NoActionMap; end
	if (smt) then Sound.SetMusicTheme = Coop_NoActionMap; Sound.ResetMusicThemeOverride = Coop_NoActionMap; end
	return r1;
end

function Coop_Broadcast(sender, ev)
	if (g_CoopOn ~= 1) then return Coop_BroadcastOrig(sender, ev); end
	if (ev == "Lead" or ev == "Follow") then Coop_EscortNote(sender, ev); end
	return Coop_AsP1(Coop_BroadcastOrig, {sender, ev; n = 2});
end

-- "Outside the map" (a kill area at the edge of the level): in single player
-- the player dies there and the checkpoint loads. In co-op one player wandering
-- off sent the whole team back: while a teammate is up inside the map, those
-- outside are put next to that teammate (CCoopManager::UpdateStory).
-- Returns 1 when it put somebody back.
function Coop_OutsidePull(sender)
	local enter = nil;
	if (type(sender.Events) == "table" and type(sender.Events.Enter) == "table") then
		for i, t in sender.Events.Enter do
			if (type(t) == "table" and t[1] == 0 and t[2] == "OutsideMap") then enter = 1; end
		end
	end
	local out = 0;
	local up = nil;
	local list = "";
	if (enter and type(sender.CoopIn) == "table") then
		for id, slot in g_CoopSlots do
			local p = System:GetEntity(id);
			if (type(p) == "table" and p.cnt and p.cnt.health and p.cnt.health > 0) then
				if (sender.CoopIn[id]) then
					if (p.theVehicle or p.coop_riding == 1) then enter = nil; end
					out = out + 1;
					list = list.." g_CoopPullBack"..slot.." = 1;";
				elseif (not (g_CoopDownable and g_CoopDownable[id] == 0)) then
					up = slot;
				end
			end
		end
	end
	if (enter and up and out > 0) then
		Coop_Log("outside the map: "..out.." player(s) put back next to player "..up);
		dostring("g_CoopPullBack = 1;"..list);
		-- (counted as gone right away: nobody is put back twice for one visit)
		local ids = {};
		for id, v in sender.CoopIn do ids[id] = 1; end
		for id, v in ids do sender.CoopIn[id] = nil; end
		return 1;
	end
	return nil;
end

-- The trigger tells about the first player only: one who walks in while a
-- teammate is still inside was missed. Looked at once a second.
g_CoopOutside = {};
function Coop_OutsideTick()
	if (g_CoopOn ~= 1) then return; end
	for id, v in g_CoopOutside do
		local e = System:GetEntity(id);
		if (type(e) == "table" and type(e.CoopIn) == "table" and e.Enabled == 1 and e.GetState and e:GetState() == "Occupied") then Coop_OutsidePull(e); end
	end
end

function Coop_OutsideMap(sender)
	if (g_CoopOn ~= 1 or type(sender) ~= "table") then return Coop_OutsideMapOrig(sender); end
	if (sender.id) then g_CoopOutside[sender.id] = 1; end
	if (Coop_OutsidePull(sender)) then return; end
	Coop_Log("outside the map: no teammate inside on foot, back to the checkpoint");
	return Coop_OutsideMapOrig(sender);
end

-- What a level event does to player 1 alone, in single player to the one player
-- there is: moved to another place (the talks with Val in Swamp, the vaccine in
-- Factory: 5 to 25 m, below the distance at which the team follows by itself),
-- healed (Swamp), shaken (the Research generator). The team gets the same.
function Coop_SlotSay(slot, name, text)   -- to the PC of a player who plays online; nil: they play here
	if (not slot or slot < 2 or not Game.CoopNetMode or Game:CoopNetMode() ~= 1) then return nil; end
	return Game:CoopNetSend(slot, name, text);
end

-- How many functions of ours lie around one of the game's: one or two is right. A number
-- that grows from level to level means that something is wrapped again and again.
if (not g_CoopDepth) then g_CoopDepth = {}; end
if (not g_CoopDepthOld) then g_CoopDepthOld = {}; end      -- (the level before, see Coop_ResetLevel)
function Coop_Wrapped(f, w)
	local n = (g_CoopDepth[f] or g_CoopDepthOld[f] or 0) + 1;
	g_CoopDepth[w] = n;
	return w;
end

function Coop_WrapReport(text)
	local most, n = 0, 0;
	for f, d in g_CoopDepth do n = n + 1; if (d > most) then most = d; end end
	Game:CoopTrack("scripts: "..text.."; "..n.." functions wrapped, at most "..most.." around one");
end

function Coop_MissionEvent(f, name)
	return Coop_Wrapped(f, function(a, b, c)
		local p1 = nil;
		if (g_CoopOn == 1) then p1 = Coop_P1(); end
		if (not p1 or not p1.cnt) then return %f(a, b, c); end
		if (%name == "Event_JumpLeadTo_2TWO" and Coop_LeadBack()) then return; end
		local q = p1:GetPos();
		local x = q.x; local y = q.y; local z = q.z;
		local h = p1.cnt.health;
		local r = %f(a, b, c);
		q = p1:GetPos();
		local dx = q.x - x; local dy = q.y - y; local dz = q.z - z;
		if (dx * dx + dy * dy + dz * dz > 9) then
			g_CoopLevelMove = 1;   -- (CCoopManager::FollowP1Teleport)
			Coop_Log("level event "..%name..": player 1 moved "..format("%.0f", sqrt(dx * dx + dy * dy + dz * dz)).." m");
		end
		local h2 = p1.cnt.health;
		local heal = type(h) == "number" and type(h2) == "number" and h2 > h;
		local shake = %name == "Event_Message04_LiftWorking" or strfind(strlower(%name), "shake");
		if (heal or shake) then
			for id, slot in g_CoopSlots do
				local p = System:GetEntity(id);
				-- (health 1: down, needs a teammate)
				if (slot ~= 1 and type(p) == "table" and p.cnt and (p.cnt.health or 0) > 1) then
					if (heal and p.cnt.health < h2) then p.cnt.health = h2; Coop_Log("level event "..%name..": P"..slot.." healed too"); end
					if (shake and p.cnt.ShakeCameraL) then p.cnt:ShakeCameraL(0.1, 8, 2); end
					if (shake) then Coop_SlotSay(slot, "Shake", "1"); end
				end
			end
		end
		return r;
	end);
end

-- "Valerie died: mission failed" kills player 1. In a co-op game the restart does
-- not depend on player 1's state (down, in a vehicle); in the tester's god mode it
-- is left out (it would only hide player 1's body).
function Coop_FailEvent(f, name)
	return Coop_Wrapped(f, function(a, b, c)
		if (g_CoopOn ~= 1) then return %f(a, b, c); end
		if (g_CoopGod == 1) then
			Coop_Log("level event "..%name..": mission failed, IGNORED (god mode)");
			return;
		end
		Coop_Log("level event "..%name..": mission failed, everybody back to the checkpoint");
		g_CoopScriptedKill = 1;   -- (CCoopManager::UpdateDamageHook restarts)
		return %f(a, b, c);
	end);
end

g_CoopMissionWrapped = {};
g_CoopMissionOld = {};
function Coop_MissionKnown(f)
	if (g_CoopMissionOld[f]) then g_CoopMissionWrapped[f] = 1; end
	return g_CoopMissionWrapped[f];
end
function Coop_PatchMissionEvents()
	if (type(Mission) ~= "table") then return; end
	local todo = {};
	for k, f in Mission do
		if (type(k) == "string" and type(f) == "function" and strsub(k, 1, 6) == "Event_" and not Coop_MissionKnown(f)
			and k ~= "Event_OutsideMap" and k ~= "Event_MissionFinished" and k ~= "Event_CutScene_FINAL") then
			todo[k] = f;
		end
	end
	for k, f in todo do
		local w = nil;
		if (strfind(k, "MissionFailed")) then w = Coop_FailEvent(f, k); else w = Coop_MissionEvent(f, k); end
		g_CoopMissionWrapped[w] = 1;
		Mission[k] = w;
	end
end

function Coop_PatchMission()
	Coop_PatchMissionEvents();
	if (type(BroadcastEvent) == "function" and BroadcastEvent ~= Coop_Broadcast) then
		Coop_BroadcastOrig = BroadcastEvent;
		BroadcastEvent = Coop_Broadcast;
	end
	if (type(Mission) == "table" and type(Mission.Event_OutsideMap) == "function" and Mission.Event_OutsideMap ~= Coop_OutsideMap) then
		Coop_OutsideMapOrig = Mission.Event_OutsideMap;
		Mission.Event_OutsideMap = Coop_OutsideMap;
	end
end

-- Triggers that end a level and only start to work once something is done. The
-- game notices a player walking in, not one already standing there: easy to
-- miss with one player, likely with four.
Coop_EndTriggers = { endmission_trigger = 1, ProximityTrigger20 = 1, Area_Finish = 1 };

-- Its Enter goes straight to the level's "mission finished" (Catacombs AreaTrigger16).
function Coop_EndsLevel(self)
	if (type(self.Events) ~= "table" or type(self.Events.Enter) ~= "table") then return nil; end
	for i, t in self.Events.Enter do
		if (type(t) == "table" and t[1] == 0 and t[2] == "MissionFinished") then return 1; end
	end
	return nil;
end

function Coop_InsideTrigger(self)
	if (type(g_CoopSlots) ~= "table") then return nil; end
	local d = self.Properties;
	if (type(d) == "table" and d.DimX and d.DimY and d.DimZ) then
		local q = self:GetPos();
		local x = q.x; local y = q.y; local z = q.z;
		for id, slot in g_CoopSlots do
			local p = System:GetEntity(id);
			if (type(p) == "table" and p.cnt and p.cnt.health and p.cnt.health > 0) then
				local m = p:GetPos();
				if (abs(m.x - x) < d.DimX / 2 + 0.3 and abs(m.y - y) < d.DimY / 2 + 0.3 and m.z < z + d.DimZ / 2 and m.z + 1.8 > z - d.DimZ / 2) then return p; end
			end
		end
		return nil;
	end
	return Coop_OtherInside(self, nil);
end

function Coop_MakeEnable(f, c)
	return Coop_Wrapped(f, function(self, sender)
		%f(self, sender);
		if (g_CoopOn ~= 1 or not self.GetName) then return; end
		Coop_EarlyDriverFire(self);
		local nm = tostring(self:GetName());
		if (not Coop_EndTriggers[nm] and not Coop_EndsLevel(self)) then return; end
		local p = Coop_InsideTrigger(self);
		Coop_Log("trigger "..nm.." now works"..((p and ", player "..tostring(Coop_Slot(p)).." is already in it") or ""));
		if (p and self.GetState and self:GetState() == "Empty" and type(%c.Empty) == "table" and %c.Empty.OnEnterArea) then
			%c.Empty.OnEnterArea(self, p, 0);
		end
	end);
end

-- A wrapper of f that runs it as the co-op player in argument number who
-- (who < 0: the .entity of argument number -who, a vehicle seat table).
function Coop_MakeAs(f, who)
	if (type(f) ~= "function" or Coop_IsWrapper[f]) then return f; end
	if (Coop_WrapOf[f]) then return Coop_WrapOf[f]; end
	local w = function(...)
		local e = nil;
		if (%who > 0) then
			e = arg[%who];
		elseif (%who == 0) then
			-- the object's own user (a mounted gun's gunner)
			if (type(arg[1]) == "table") then e = arg[1].user; end
		else
			local t = arg[-%who];
			if (type(t) == "table") then e = t.entity; end
		end
		return Coop_CallAs(e, %f, arg);
	end
	Coop_WrapOf[f] = w;
	Coop_IsWrapper[w] = 1;
	Coop_Wrapped(f, w);
	return w;
end

---------------------------------------------------------------------------
-- Triggers: who is inside. A trigger "leaves" only when the last co-op
-- player inside leaves (it left as soon as any one of them walked out).

function Coop_InsideAdd(self, e)
	if (Coop_Slot(e)) then
		if (type(self.CoopIn) ~= "table") then self.CoopIn = {}; end
		self.CoopIn[e.id] = 1;
	end
end

-- Another living co-op player still inside (e has just left), or nil.
function Coop_OtherInside(self, e)
	if (type(self.CoopIn) ~= "table") then return nil; end
	if (type(e) == "table" and e.id) then self.CoopIn[e.id] = nil; end
	local found = nil;
	local gone = {};
	for id, v in self.CoopIn do
		local p = System:GetEntity(id);
		if (p and p.cnt and p.cnt.health and p.cnt.health > 0 and Coop_Slot(p)) then
			found = p;
		else
			gone[id] = 1;
		end
	end
	for id, v in gone do self.CoopIn[id] = nil; end
	return found;
end

function Coop_RecordEnter(self, e, a, b)
	if (g_CoopOn == 1) then Coop_InsideAdd(self, e); end
end

-- left while the trigger was off or not entered (it has no handler for that):
-- they counted as inside for good, and the trigger never "left" again
function Coop_RecordLeave(self, e, a, b)
	if (type(self.CoopIn) == "table" and type(e) == "table" and e.id) then self.CoopIn[e.id] = nil; end
end

function Coop_MakeEnter(f)
	if (type(f) ~= "function" or Coop_IsWrapper[f]) then return f; end
	local w = function(self, e, a, b)
		-- the first moments of a level or load: the level's start triggers (put
		-- the player in the start boat...) are player 1's, partners spawning on
		-- top of them do not fire them
		if (g_CoopOn == 1 and g_CoopTrigGrace and type(_time) == "number" and _time < g_CoopTrigGrace) then
			local s = Coop_Slot(e);
			if (s and s > 1) then return; end
		end
		if (g_CoopOn == 1) then Coop_InsideAdd(self, e); end
		return Coop_CallAs(e, %f, {self, e, a, b; n = 4});
	end
	Coop_IsWrapper[w] = 1;
	return w;
end

function Coop_MakeLeave(f)
	if (type(f) ~= "function" or Coop_IsWrapper[f]) then return f; end
	local w = function(self, e, a, b)
		if (g_CoopOn == 1 and Coop_Slot(e)) then
			local other = Coop_OtherInside(self, e);
			if (other) then
				-- still occupied: the one who is left takes over
				if (self.Who == e) then self.Who = other; end
				return;
			end
		end
		return Coop_CallAs(e, %f, {self, e, a, b; n = 4});
	end
	Coop_IsWrapper[w] = 1;
	return w;
end

-- Every state table of a trigger class: enter/leave/contact handlers.
function Coop_PatchStates(c)
	for k, s in c do
		if (type(s) == "table" and k ~= "Properties" and k ~= "PropertiesInstance" and k ~= "Editor" and k ~= "CoopIn"
			and (s.OnEnterArea or s.OnLeaveArea or s.OnContact) and (not s.CoopPatched)) then
			s.CoopPatched = 1;
			if (s.OnEnterArea) then
				s.OnEnterArea = Coop_MakeEnter(s.OnEnterArea);
			elseif (s.OnLeaveArea) then
				s.OnEnterArea = Coop_RecordEnter;
			end
			if (s.OnLeaveArea) then
				s.OnLeaveArea = Coop_MakeLeave(s.OnLeaveArea);
			elseif (s.OnEnterArea) then
				s.OnLeaveArea = Coop_RecordLeave;
			end
			if (s.OnContact) then s.OnContact = Coop_MakeAs(s.OnContact, 2); end
		end
	end
end

---------------------------------------------------------------------------
-- Damage areas (fire, gas, radiation): each player inside takes the damage
-- (the game hurt player 1, whoever was inside).

function Coop_DA_Enter(self, player, areaId)
	if (g_CoopOn ~= 1) then return Coop_DA_Orig.Enter(self, player, areaId); end
	if (type(self.CoopIn) ~= "table") then self.CoopIn = {}; end
	if (type(player) == "table" and player.id) then self.CoopIn[player.id] = 1; end
	if (self:GetState() ~= "Active") then self:GotoState("Active"); end
end

function Coop_DA_EnterActive(self, player, areaId)
	if (g_CoopOn ~= 1) then return; end
	if (type(self.CoopIn) ~= "table") then self.CoopIn = {}; end
	if (type(player) == "table" and player.id) then self.CoopIn[player.id] = 1; end
end

function Coop_DA_Leave(self, player, areaId)
	if (g_CoopOn ~= 1) then return Coop_DA_Orig.Leave(self, player, areaId); end
	if (type(self.CoopIn) == "table" and type(player) == "table" and player.id) then self.CoopIn[player.id] = nil; end
	local any = nil;
	if (type(self.CoopIn) == "table") then
		for id, v in self.CoopIn do any = 1; end
	end
	if (not any) then self:GotoState("Inactive"); end
end

function Coop_DA_Fade(self, player, areaId, fade)
	if (g_CoopOn ~= 1) then return Coop_DA_Orig.Fade(self, player, areaId, fade); end
	if (type(self.CoopIn) ~= "table") then self.CoopIn = {}; end
	if (type(player) == "table" and player.id) then self.CoopIn[player.id] = fade; end
	self.curDamageRate = self.Properties.damageRate * fade;
end

function Coop_DA_Update(self, dt)
	if (g_CoopOn ~= 1) then return Coop_DA_Orig.Update(self, dt); end
	if (self.isEnabled == 0 or type(self.CoopIn) ~= "table") then return; end
	if (type(self.CoopDmg) ~= "table") then self.CoopDmg = {}; end
	local gone = {};
	for id, fade in self.CoopIn do
		local p = System:GetEntity(id);
		if (p and p.cnt and p.cnt.health and p.cnt.health > 0) then
			local d = self.CoopDmg[id];
			if (not d) then d = 0; end
			d = d + self.Properties.damageRate * fade * dt;
			if (d > 1) then
				local hit = {
					damage = d, target = p, shooter = p, dir = {x = 0, y = 0, z = 1},
					landed = 1, impact_force_mul_final = 0, impact_force_mul = 0,
					damage_type = "normal",
				};
				p:Damage(hit);
				d = 0;
			end
			self.CoopDmg[id] = d;
		elseif (not p) then
			gone[id] = 1;
		end
	end
	for id, v in gone do self.CoopIn[id] = nil; self.CoopDmg[id] = nil; end
end

function Coop_PatchDamageArea(c)
	if (type(c.Client) ~= "table" or type(c.Client.Inactive) ~= "table" or type(c.Client.Active) ~= "table") then return; end
	local i = c.Client.Inactive;
	local a = c.Client.Active;
	if (i.CoopPatched) then return; end
	i.CoopPatched = 1;
	Coop_DA_Orig = { Enter = i.OnEnterArea, Leave = a.OnLeaveArea, Fade = a.OnProceedFadeArea, Update = a.OnUpdate };
	i.OnEnterArea = Coop_DA_Enter;
	a.OnEnterArea = Coop_DA_EnterActive;
	a.OnLeaveArea = Coop_DA_Leave;
	a.OnProceedFadeArea = Coop_DA_Fade;
	a.OnUpdate = Coop_DA_Update;
end

---------------------------------------------------------------------------
-- Entity classes, patched as soon as their script is loaded (before the
-- level's entities of the class start), see CCoopManager::OnEntityScriptLoaded.

Coop_TriggerClasses = {
	ProximityTrigger = 1, ProximityKeyTrigger = 1, SmartProximityTrigger = 1,
	AreaTrigger = 1, ImpulseTrigger = 1, MultipleTrigger = 1,
};

function Coop_MakePickLog(f, ev)
	return function(self, sender)
		if (g_CoopOn == 1 and self.GetName) then
			local to = "";
			if (type(self.Events) == "table" and type(self.Events[%ev]) == "table") then
				for i, t in self.Events[%ev] do
					if (type(t) == "table") then
						local nm = "the level script";
						if (t[1] and t[1] ~= 0) then
							nm = "entity "..tostring(t[1]);
							local e = System:GetEntity(t[1]);
							if (type(e) == "table" and e.GetName) then nm = tostring(e:GetName()); end
						end
						to = to.." "..nm..":"..tostring(t[2]);
					end
				end
			end
			if (to == "") then to = " nothing"; end
			Coop_Log("pickup event: "..tostring(self:GetName()).." "..%ev.." reaches"..to);
		end
		return %f(self, sender);
	end
end

-- A seat in a save, for a body the load did not bring back under that number (players get a new
-- one, a dead crew member none), saved while climbing out: the game's script stopped with an
-- error there, the vehicle's other seats stayed unread and the rest of the save was read from
-- the wrong place. Both numbers are read, the seat is left as the load made it.
function Coop_VC_LoadTable(self, func, tbl, stm)
	local id = stm:ReadInt();
	local st = stm:ReadInt();
	if (id ~= 0 and (st == 1 or st == 5)) then
		local e = System:GetEntity(id);
		if (type(e) ~= "table" or not e.cnt or e.driverT) then
			g_CoopSeatsLeft = (g_CoopSeatsLeft or 0) + 1;
			Coop_Log("load: who was getting in or out of "..tostring(self.GetName and self:GetName()).." (entity "..id..") is not there by that number, seat left alone");
			return;
		end
	end
	local v = { id, st; n = 2, at = 0 };
	v.ReadInt = function(s) s.at = s.at + 1; return s[s.at]; end;
	return Coop_VC_LoadTableOrig(self, func, tbl, v);
end

function Coop_PatchClass(name)
	if (type(VC) == "table" and type(VC.LoadTable) == "function" and VC.LoadTable ~= Coop_VC_LoadTable) then
		Coop_VC_LoadTableOrig = VC.LoadTable;
		VC.LoadTable = Coop_VC_LoadTable;
	end
	if (Game and type(Game.SendMessage) == "function" and Game.SendMessage ~= Coop_SendMessage) then
		Coop_SendMessageOrig = Game.SendMessage;
		Game.SendMessage = Coop_SendMessage;
	end
	if (Game) then Coop_PatchVideos(); end
	Coop_PatchBoatTouch();
	-- BasePickup's Server states call BasePickup.AttemptPick directly, so the
	-- shared function is wrapped (again whenever a pickup script reloads it)
	if (type(BasePickup) == "table" and type(BasePickup.AttemptPick) == "function" and BasePickup.AttemptPick ~= Coop_PickupAttempt) then
		Coop_PickupOrig = BasePickup.AttemptPick;
		BasePickup.AttemptPick = Coop_PickupAttempt;
	end
	local c = getglobal(name);
	if (type(c) ~= "table" or c.CoopPatched) then return; end
	c.CoopPatched = 1;
	local what = nil;
	-- vehicles: tester god mode (coop_god) also keeps the vehicle players sit in whole
	if (type(c.driverT) == "table" and type(c.Server) == "table") then
		Coop_PatchVehicleDamage(c.Server);
		for k, st in c.Server do
			if (type(st) == "table") then Coop_PatchVehicleDamage(st); end
		end
	end
	if (Coop_IsGunCar(c)) then Coop_PatchGunBinds(c); end
	-- helicopters (the Gunship at the end of Boat): the test damage counts, the
	-- tracker says who hit it and how much is left
	if (c.hely and type(c.Server) == "table") then Coop_PatchHeliDamage(c); end
	-- the levels blow up leftover boats behind the player and spare the one the
	-- player drives: any boat with a co-op player in it is spared
	if (type(c.driverT) == "table" and type(c.Event_KillTriger) == "function" and strfind(name, "oat")) then
		local kill = c.Event_KillTriger;
		c.Event_KillTriger = function(self, params)
			if (g_CoopOn == 1 and Coop_VehicleHasPlayer(self)) then
				Coop_Log("boat "..tostring(self:GetName()).." not blown up by the level: a player is in it");
				return;
			end
			return %kill(self, params);
		end
	end
	if (AIBehaviour) then Coop_PatchAILog(); end
	if (type(c.Event_Open) == "function" and type(c.Event_Close) == "function") then
		local evs = { "Open", "Close", "Unlocked", "Activate", "Deactivate" };
		if (strfind(name, "levator")) then evs = { "Open", "Close", "Opened", "Closed", "Activate", "Deactivate" }; end
		for i = 1, getn(evs) do
			local k = "Event_"..evs[i];
			if (type(c[k]) == "function") then c[k] = Coop_MakeDoorLog(c[k], evs[i]); end
		end
	end
	if (Coop_TriggerClasses[name]) then
		Coop_PatchStates(c);
		if (type(c.Event_Enter) == "function") then c.Event_Enter = Coop_MakeTrigLog(c.Event_Enter); end
		if (type(c.Event_Unlocked) == "function") then c.Event_Unlocked = Coop_MakeUnlockLog(c.Event_Unlocked); end
		if (type(c.Event_Enable) == "function") then c.Event_Enable = Coop_MakeEnable(c.Event_Enable, c); end
		what = "triggers: any player, left only when the last one leaves";
	end
	-- explosives and mission items: their level event and what it reaches, in the tracker
	if (type(c.Event_PickupGenericPickUp) == "function") then c.Event_PickupGenericPickUp = Coop_MakePickLog(c.Event_PickupGenericPickUp, "PickupGenericPickUp"); end
	if (type(c.Event_PickupExploPickUp) == "function") then c.Event_PickupExploPickUp = Coop_MakePickLog(c.Event_PickupExploPickUp, "PickupExploPickUp"); end
	if (type(c.IsValidSource) == "function") then
		c.IsValidSource = Coop_MakeAs(c.IsValidSource, 2);
	end
	if (name == "DamageArea") then
		Coop_PatchDamageArea(c);
		what = "damage area hurts each player inside";
	elseif (name == "ProximityDamage" and type(c.CanBeDamaged) == "function") then
		c.CanBeDamaged = Coop_MakeAs(c.CanBeDamaged, 2);
		what = "proximity damage: players 2-4 as player 1";
	elseif (strsub(name, 1, 13) == "MountedWeapon") then
		-- mounted guns: the level's "player in / out" events for players 2-4 too
		local tabs = { c.Client, c.Server };
		for i = 1, 2 do
			local t = tabs[i];
			if (type(t) == "table") then
				for k, s in t do
					if (type(s) == "table" and type(s.OnBind) == "function") then s.OnBind = Coop_MakeAs(s.OnBind, 2); end
					-- "Press USE to use the machinegun": the game told only player 1
					if (i == 1 and type(s) == "table" and type(s.OnContact) == "function") then s.OnContact = Coop_MakeAs(s.OnContact, 2); end
				end
			end
		end
		if (type(c.ReleaseUser) == "function") then c.ReleaseUser = Coop_MakeAs(c.ReleaseUser, 0); end
		if (type(c.SetGunner) == "function") then c.SetGunner = Coop_MakeMountLog(Coop_MakeAs(c.SetGunner, 2)); end
		c.CoopMounted = 1;
		what = "mounted gun: players 2-4 as player 1";
	elseif (name == "Player" and type(c.Client) == "table") then
		-- a hit on players 2-4: their own camera shake and red hit-direction edges
		for k, st in c.Client do
			if (type(st) == "table" and type(st.OnDamage) == "function") then st.OnDamage = Coop_MakeAs(st.OnDamage, 1); end
		end
		Coop_PatchPlayerCollision();
		-- binoculars / heat goggles keys: per view in a co-op game
		if (type(c.ItemActivation) == "table") then
			for item = 0, 1 do
				if (type(c.ItemActivation[item]) == "function") then
					c.ItemActivation[item] = Coop_MakeItemSwitch(c.ItemActivation[item], item);
				end
			end
		end
		what = "players 2-4 feel their hits (shake, hit direction)";
	elseif (name == "PlaceableExplo") then
		-- planted charges: tracker lines (placed by whom, countdown, explosion),
		-- and the countdown text for a partner who has no server slot of their
		-- own goes to player 1's slot instead of nowhere
		if (type(c.Event_ExplosivePlaced) == "function") then
			Coop_Explo_Placed = c.Event_ExplosivePlaced;
			c.Event_ExplosivePlaced = function(self, sender)
				local who = "?";
				if (self.target) then
					local e = System:GetEntity(self.target);
					if (type(e) == "table" and e.GetName) then who = e:GetName(); end
				end
				Coop_Log("charge placed at "..self:GetName().." by "..who..", countdown "..tostring(self.Properties.countdown).." s, active "..tostring(self.bActive));
				if (type(_time) == "number") then g_CoopCharges[self.id] = { step = -99, at = _time + 1.1 }; end
				return Coop_Explo_Placed(self, sender);
			end
		end
		if (type(c.Event_Explode) == "function") then
			Coop_Explo_Explode = c.Event_Explode;
			c.Event_Explode = function(self, sender)
				Coop_Log("charge "..self:GetName().." exploded");
				return Coop_Explo_Explode(self, sender);
			end
		end
		if (type(c.PrintMessage) == "function") then
			Coop_Explo_Print = c.PrintMessage;
			c.PrintMessage = function(self, id, msg)
				if (g_CoopOn == 1 and id and id ~= 0 and _localplayer and id ~= _localplayer.id and not Server:GetServerSlotByEntityId(id)) then
					id = 0;
				end
				return Coop_Explo_Print(self, id, msg);
			end
		end
		what = "planted charges: tracker lines, partner countdown text";
	elseif (name == "Forklift" and type(c.Event_GoPath) == "function") then
		Coop_Forklift_GoPath = c.Event_GoPath;
		c.Event_GoPath = Coop_CallToForklift;
	elseif (name == "ChainSwing" and type(c.OnDamage) == "function") then
		Coop_Chain_Orig = c.OnDamage;
		c.OnDamage = function(self, hit)
			local was = self.bWasDetached;
			local r = Coop_Chain_Orig(self, hit);
			if (was ~= 1 and self.bWasDetached == 1 and g_CoopOn == 1) then
				local who = "somebody";
				if (type(hit) == "table" and type(hit.shooter) == "table") then
					if (Coop_Slot(hit.shooter)) then who = "P"..Coop_Slot(hit.shooter); elseif (hit.shooter.GetName) then who = tostring(hit.shooter:GetName()); end
				end
				Coop_Log("hit: chain "..tostring(self:GetName()).." cut by "..who);
			end
			return r;
		end
		what = "hanging chains: easier to hit";
	elseif (name == "FlyingFox" and type(c.Client) == "table") then
		-- zip line: players 2-4 get the prompt (it sent enemies a "use the wire" signal)
		for k, st in c.Client do
			if (type(st) == "table" and type(st.OnContact) == "function") then st.OnContact = Coop_MakeAs(st.OnContact, 2); end
		end
		what = "zip line prompt for players 2-4";
	elseif (type(c.CanOpenDoor) == "function") then
		-- "player only" doors open for players 2-4 as well
		c.CanOpenDoor = Coop_MakeAs(c.CanOpenDoor, 2);
		what = "player-only doors open for players 2-4";
	elseif (type(c.Pick) == "function" and type(c.Client) == "table" and type(c.Client.Active) == "table"
		and type(c.Client.Active.OnContact) == "function") then
		-- pickups: the "drop your weapon to pick this up" text for players 2-4
		c.Client.Active.OnContact = Coop_MakeAs(c.Client.Active.OnContact, 2);
		what = "pickup prompts for players 2-4";
	elseif (name == "Paraglider" and type(c.Event_DriverIn) == "function") then
		-- the glider's look limits and "switch view" text for players 2-4 too
		Coop_Glider_Orig = c.Event_DriverIn;
		c.Event_DriverIn = function(self, params)
			if (type(self.driverT) == "table" and self.driverT.entity) then
				return Coop_CallAs(self.driverT.entity, Coop_Glider_Orig, {self, params});
			end
			return Coop_Glider_Orig(self, params);
		end
		-- a flying glider "collides" with anything it touches and drops its
		-- pilot (Paraglider:OnContactServer); co-op gliders take off side by side,
		-- so touching another player or glider no longer drops anyone
		if (type(c.OnContactServer) == "function") then
			Coop_Glider_OrigContact = c.OnContactServer;
			c.OnContactServer = function(self, collider)
				if (g_CoopOn == 1 and type(self.driverT) == "table" and self.driverT.entity and collider ~= self.driverT.entity and type(collider) == "table"
					and (collider.bParaglider or Coop_Slot(collider) or (collider.theVehicle and collider.theVehicle.bParaglider))) then
					return;
				end
				return Coop_Glider_OrigContact(self, collider);
			end
		end
		what = "glider set up for players 2-4";
	elseif (type(c.ClientHooks) == "table" and type(c.ClientHooks.OnExplode) == "function" and c.flashTime) then
		-- flashbang: the white-out in the view of each player who sees it
		Coop_Flash_Orig = c.ClientHooks.OnExplode;
		c.ClientHooks.OnExplode = Coop_FlashExplode;
		what = "flashbang blinds each player who sees it, in their own view";
	elseif (name == "Waypoint" and type(c.OnContact) == "function") then
		c.OnContact = Coop_MakeAs(c.OnContact, 2);
		what = "waypoint: any player";
	elseif (name == "Ladder" and type(c.OnEnterArea) == "function" and type(c.OnLeaveArea) == "function") then
		c.OnEnterArea = Coop_MakeLadderEnter(c.OnEnterArea);
		c.OnLeaveArea = Coop_MakeLadderLeave(c.OnLeaveArea);
		what = "ladder: whoever jumped off does not take it again at once";
	end
	if (what) then Coop_Log("level scripts: "..name.." - "..what); end
end

---------------------------------------------------------------------------
-- Vehicles (VehicleCommon): a co-op partner getting in or out is set up as
-- the game sets up player 1 (but player 1's controls are left alone), a
-- locked vehicle refuses them as it refuses player 1, and enemies hear a
-- vehicle they drive.

function Coop_VC_UpdateServerCommonT(self, dt)
	local r = Coop_VC_Orig_USCT(self, dt);
	if (g_CoopOn == 1 and self.bDriverInTheVehicle == 1 and type(self.driverT) == "table") then
		local d = self.driverT.entity;
		local s = Coop_Slot(d);
		if (s and s > 1 and d ~= _localplayer) then
			local rad = 30;
			if (self.Properties and self.Properties.fAISoundRadius) then rad = self.Properties.fAISoundRadius; end
			AI:SoundEvent(self.id, self:GetPos(), rad, 1, 0, d.id);
		end
	end
	return r;
end

function Coop_VC_GetAvailablePosition(self, player)
	local t;
	local g = self.CoopGunSeat and self.gunnerT;
	if (g and (not g.entity)) then
		-- (the Buggy's gun seat, once made: USE gives a place beside the driver, the gun
		-- is for the 4th player and for whoever changes seats to it)
		self.gunnerT = nil;
		t = Coop_VC_OrigGAP(self, player);
		self.gunnerT = g;
	else
		t = Coop_VC_OrigGAP(self, player);
	end
	if (type(t) ~= "table" or type(self.passengersTT) ~= "table" or (not t.sit_anim) or (not self.passengerLimit)) then return t; end
	local isPass = nil;
	local used = {};
	for idx = 1, self.passengerLimit do
		local q = self.passengersTT[idx];
		if (type(q) == "table") then
			if (q == t) then isPass = 1; end
			if (q.entity and q.sit_anim) then used[q.sit_anim] = 1; end
		end
	end
	if ((not isPass) or (not used[t.sit_anim])) then return t; end
	for idx = 1, self.passengerLimit do
		local q = self.passengersTT[idx];
		if (type(q) == "table" and (not q.entity) and q.sit_anim and (not used[q.sit_anim]) and VC:IsTableAvailable(q)) then
			return q;
		end
	end
	-- every free seat's pose is taken: no game seat (they would sit inside
	-- another player); a co-op player rides along on the vehicle instead
	if (Coop_Slot(player) and Coop_Slot(player) > 1) then return nil; end
	return t;
end

function Coop_PatchVC()
	if (type(VC) ~= "table" or VC.CoopPatched) then return; end
	VC.CoopPatched = 1;
	if (type(VC.AddUserT) == "function") then VC.AddUserT = Coop_MakeAs(VC.AddUserT, -2); end
	-- which seat each player gets (helper, sitting pose) in the tracker
	if (type(VC.AddUserT) == "function") then
		Coop_VC_OrigAddUserT = VC.AddUserT;
		VC.AddUserT = function(self, tbl)
			if (type(tbl) == "table" and type(tbl.entity) == "table" and type(self) == "table" and self.GetName) then
				local idx = "?";
				if (type(self.passengersTT) == "table") then
					for i = 1, getn(self.passengersTT) do if (self.passengersTT[i] == tbl) then idx = i; end end
				end
				if (tbl == self.driverT) then idx = "driver"; elseif (tbl == self.gunnerT) then idx = "gunner"; end
				Coop_Log("seat: "..tostring(tbl.entity:GetName()).." takes "..tostring(self:GetName()).." seat "..idx.." (helper "..tostring(tbl.helper)..", pose "..tostring(tbl.sit_anim)..")");
			end
			return Coop_VC_OrigAddUserT(self, tbl);
		end
	end
	if (type(VC.UserEntered) == "function") then
		Coop_VC_OrigEntered = VC.UserEntered;
		VC.UserEntered = function(self, tbl)
			local r = Coop_VC_OrigEntered(self, tbl);
			Coop_GunPlace(self, tbl);
			return r;
		end
	end
	if (type(VC.CyclePosition) == "function") then
		Coop_VC_OrigCycle = VC.CyclePosition;
		VC.CyclePosition = function(self, user)
			-- the sprint button: the gun seat is one of the places to change to
			if (g_CoopOn == 1 and Coop_Slot(user) and Coop_IsGunCar(self)) then Coop_GunSeat(self); end
			return Coop_VC_OrigCycle(self, user);
		end
	end
	if (type(VC.ReleaseUser) == "function") then VC.ReleaseUser = Coop_MakeAs(VC.ReleaseUser, -2); end
	-- every way out of a seat is in the tracker, with the reason where it is known
	if (type(VC.ReleaseUser) == "function") then
		Coop_VC_OrigRelease = VC.ReleaseUser;
		VC.ReleaseUser = function(self, tbl, inBoat)
			if (type(tbl) == "table" and Coop_Slot(tbl.entity) and type(self) == "table" and self.GetName) then
				local since = "";
				if (type(tbl.entertime) == "number" and type(_time) == "number") then since = " after "..format("%.1f", _time - tbl.entertime).." s"; end
				Coop_Log("seat: P"..Coop_Slot(tbl.entity).." leaves "..tostring(self:GetName())..since..", "..tostring(g_CoopOutWhy or "USE, down or a script"));
			end
			return Coop_VC_OrigRelease(self, tbl, inBoat);
		end
	end
	if (type(VC.EveryoneOutForce) == "function") then
		Coop_VC_OrigAllOut = VC.EveryoneOutForce;
		VC.EveryoneOutForce = function(self)
			local why = "reset or taken away";
			if (self.bExploded == 1) then why = "destroyed";
			elseif (type(self.flipTime) == "number" and self.flipTime > 3) then why = "on its side or roof for "..format("%.1f", self.flipTime).." s";
			elseif (type(self.inWarterTime) == "number" and self.inWarterTime > 1) then why = "under water for "..format("%.1f", self.inWarterTime).." s"; end
			if (self.cnt and type(self.cnt.engineHealthReadOnly) == "number") then why = why..", engine "..format("%.0f", self.cnt.engineHealthReadOnly); end
			g_CoopOutWhy = "the vehicle puts everybody out ("..why..")";
			local r = Coop_VC_OrigAllOut(self);
			g_CoopOutWhy = nil;
			return r;
		end
	end
	if (type(VC.InitLeaving) == "function") then VC.InitLeaving = Coop_MakeAs(VC.InitLeaving, -2); end
	-- the level hands a car to its crew (GoChase, GoPath ...) while a player drives it: the
	-- player was thrown out (Pier: drivetopier in AreaTrigger36). The check is in the game's
	-- own script, but commented out.
	if (type(VC.FreeToUse) == "function") then
		Coop_VC_OrigFreeToUse = VC.FreeToUse;
		VC.FreeToUse = function(self)
			if (g_CoopOn == 1 and type(self) == "table" and type(self.driverT) == "table" and self.driverT.entity and Coop_Slot(self.driverT.entity)) then
				Coop_Log("the level wants "..tostring(self:GetName()).." for its crew: P"..Coop_Slot(self.driverT.entity).." drives it and keeps it");
				return 0;
			end
			return Coop_VC_OrigFreeToUse(self);
		end
	end
	if (type(VC.DropPeople) == "function") then
		Coop_VC_OrigDrop = VC.DropPeople;
		VC.DropPeople = function(self)
			if (Coop_KeepCar(self)) then return; end
			g_CoopOutWhy = "the level or the vehicle's crew puts everybody out";
			local r = Coop_VC_OrigDrop(self);
			g_CoopOutWhy = nil;
			return r;
		end
	end
	if (type(VC.AllowedToDrive) == "function") then VC.AllowedToDrive = Coop_MakeAs(VC.AllowedToDrive, 2); end
	-- "Press USE to drive / ride" and "vehicle damaged" texts for players 2-4
	if (type(VC.OnContactClientT) == "function") then VC.OnContactClientT = Coop_MakeAs(VC.OnContactClientT, 2); end
	-- a rider (sitting in the boat) gets no "push the boat" / "drive" text: USE gets them out
	if (type(VC.OnContactClientT) == "function") then
		Coop_VC_OrigContactT = VC.OnContactClientT;
		VC.OnContactClientT = function(self, player)
			if (type(player) == "table" and player.coop_riding == 1) then return; end
			return Coop_VC_OrigContactT(self, player);
		end
	end
	if (type(VC.OnContactClientDead) == "function") then VC.OnContactClientDead = Coop_MakeAs(VC.OnContactClientDead, 2); end
	-- Passenger seats that share one sitting animation put the bodies in one
	-- place (the truck's right-side bench, b137: two riders in one spot): a
	-- player gets a free seat whose animation nobody in it uses yet, if any.
	if (type(VC.GetAvailablePosition) == "function") then
		Coop_VC_OrigGAP = VC.GetAvailablePosition;
		VC.GetAvailablePosition = Coop_VC_GetAvailablePosition;
	end
	if (type(VC.UpdateServerCommonT) == "function") then
		Coop_VC_Orig_USCT = VC.UpdateServerCommonT;
		VC.UpdateServerCommonT = Coop_VC_UpdateServerCommonT;
	end
	Coop_Log("level scripts: vehicles - players 2-4 get in and out as player 1, enemies hear them drive");
end

-- The level's "everybody out" is for a car's enemy crew (all of them: Training's
-- make_buggy_ai_exit_buggy1, Boat's patrols, Swamp), set off by any enemy who walks by, and it
-- threw the players out of a car they had taken. Nobody of the enemy drives it: players stay,
-- enemies still aboard get out. Cars only. Returns 1 when that was done.
function Coop_KeepCar(v)
	if (g_CoopOn ~= 1 or type(v) ~= "table" or (not v.IsCar) or type(v.driverT) ~= "table") then return nil; end
	local d = v.driverT.entity;
	if (d and (not Coop_Slot(d))) then return nil; end
	local ours = nil;
	if (d) then ours = Coop_Slot(d); end
	local i;
	if (type(v.passengersTT) == "table") then
		for i = 1, (v.passengerLimit or 0) do
			if (type(v.passengersTT[i]) == "table" and v.passengersTT[i].entity) then ours = ours or Coop_Slot(v.passengersTT[i].entity); end
		end
	end
	if (type(v.gunnerT) == "table" and v.gunnerT.entity) then ours = ours or Coop_Slot(v.gunnerT.entity); end
	if (not ours) then return nil; end
	if (not d) then VC.AIDriver(v, 0); end      -- (its driver is out: as the original does, the AI lets go of it)
	if (type(v.gunnerT) == "table" and v.gunnerT.entity and (not Coop_Slot(v.gunnerT.entity))) then VC.InitLeaving(v, v.gunnerT); end
	if (type(v.passengersTT) == "table") then
		for i = 1, (v.passengerLimit or 0) do
			if (type(v.passengersTT[i]) == "table" and v.passengersTT[i].entity and (not Coop_Slot(v.passengersTT[i].entity))) then VC.InitLeaving(v, v.passengersTT[i]); end
		end
	end
	Coop_Log("the level wants everybody out of "..tostring(v:GetName())..": P"..ours.." has it, the players stay");
	return 1;
end

-- A car whose gun only the driver fires (the Buggy's minigun).
function Coop_IsGunCar(v)
	return type(v) == "table" and v.fileGunModel == "Objects/Vehicles/Mounted_gun/mounted_gun_buggy.cga"
		and type(v.driverT) == "table" and type(v.passengersTT) == "table" and (v.gunnerT == nil or v.CoopGunSeat == 1);
end

-- Its gun seat (made on first use, from the passenger seat's pose): the game gives
-- the weapon to whoever sits there and takes it, and the crosshair, from the
-- driver; when the gunner leaves, the driver has both again.
function Coop_GunSeat(v)
	if ((not v.cnt) or (not v.cnt.SetWeaponName)) then return nil; end
	if (v.gunnerT) then return v.gunnerT; end
	local src = v.passengersTT[1];
	if (type(src) ~= "table") then return nil; end
	-- (not new(): it copies whoever sits there too, and the vehicle with them, without end)
	local g = {};
	for k, f in src do g[k] = f; end
	g.exitPos = nil;
	g.type = PVS_GUNNER;
	g.in_helper = "gun";
	g.CoopGun = 1;
	if (g_CoopGunAnim) then g.sit_anim = g_CoopGunAnim; g.animations = nil; end
	g.out_ang = 180;
	g.message = "@gunnerhumvee";
	g.entity = nil;
	g.state = 0;
	g.time = 0;
	g.exittime = 0;
	g.entertime = 0;
	v.gunnerT = g;
	v.CoopGunSeat = 1;
	v.cnt:SetWeaponName("VehicleMountedAutoMG", "VehicleMountedAutoMG");
	Coop_Log("vehicle "..tostring(v:GetName()).." gets its gun seat");
	return g;
end

-- The body sat on top of the gun frame (399): the seat's place is the gun's helper, lowered.
-- g_CoopGunDZ (metres, negative = down) and g_CoopGunAnim are for the tests that find the look.
g_CoopGunDZ = -1.2;
g_CoopGunAnim = "humvee_gunner_sit";   -- standing at the gun as in the Humvee (pictures of 405: seated sits on the rail; standing at -1.0 has the boots at rail height)
function Coop_GunPlace(self, tbl)
	if (type(tbl) == "table" and tbl.CoopGun and type(tbl.entity) == "table" and tbl.in_helper) then
		local h = self:GetHelperPos(tbl.in_helper, 1);
		if (type(h) == "table") then
			tbl.entity:SetPos({ x = h.x, y = h.y, z = h.z + g_CoopGunDZ });
		end
	end
end

-- Self-test "gunseat": the gunner of this Buggy sits with pose k (1 seated, 2 standing) at the
-- height dz; (re)seats player pid there; the pose is the seat's own from then on.
function Coop_TestGunSit(vid, pid, k, dz)
	local v, p = System:GetEntity(vid), System:GetEntity(pid);
	if (type(v) ~= "table" or type(p) ~= "table" or (not Coop_IsGunCar(v))) then g_CoopSeatResult = 0; return; end
	local g = Coop_GunSeat(v);
	if (not g) then g_CoopSeatResult = 0; return; end
	if (type(g.entity) == "table") then VC.ReleaseUser(v, g); end
	g_CoopGunDZ = dz;
	if (k == 2) then
		g_CoopGunAnim = "humvee_gunner_sit";
		g.sit_anim = "humvee_gunner_sit";
		g.animations = nil;
	else
		g_CoopGunAnim = nil;
		g.sit_anim = v.passengersTT[1].sit_anim;
		g.animations = v.passengersTT[1].animations;
	end
	if (p.theVehicle) then g_CoopSeatResult = 0; return; end
	if (p.cnt) then p.cnt.use_pressed = nil; end
	p.lasttouchedvehicle = nil;
	g.exittime = 0;
	g.entity = p;
	VC.AddUserT(v, g);
	g_CoopSeatResult = 1;
end

-- Somebody is put at the gun from outside (a checkpoint that was saved with them there):
-- the vehicle is new and has no such seat yet, the game's script stopped with an error.
function Coop_PatchGunBinds(c)
	local tabs = { c.Client, c.Server };
	for i = 1, 2 do
		if (type(tabs[i]) == "table") then
			for k, s in tabs[i] do
				if (type(s) == "table" and not s.CoopGunBind) then
					if (type(s.OnBind) == "function") then
						s.CoopGunBind = 1;
						local f = s.OnBind;
						s.OnBind = function(self, player, n)
							if (n == 1 and (not self.gunnerT) and Coop_IsGunCar(self)) then Coop_GunSeat(self); end
							return %f(self, player, n);
						end
					end
					if (type(s.OnUnBind) == "function") then
						s.CoopGunBind = 1;
						local f = s.OnUnBind;
						s.OnUnBind = function(self, player, n)
							if (n == 1 and not self.gunnerT) then return; end
							return %f(self, player, n);
						end
					end
				end
			end
		end
	end
end

-- A co-op partner takes a free seat of the vehicle's own: the gunner's,
-- then a passenger's (never the driver's). 1 = gunner, 2 = passenger, 3 = the
-- gun seat of a car whose gun only the driver fires (Buggy; only the 4th player
-- aboard is put there), 0 = none.
-- nAboard = team members already in or riding the vehicle, nActive = team size.
function Coop_GunSeatFree(vid)
	local v = System:GetEntity(vid);
	if (Coop_IsGunCar(v) and v.bExploded ~= 1 and v.driverT.entity and ((not v.gunnerT) or not v.gunnerT.entity)) then return 1; end
	return 0;
end

-- A partner's body from a checkpoint saved in a vehicle is replaced by a new one (it
-- cannot walk): the new one takes the seat of the old.
function Coop_NoteSeat(pid)
	local p = System:GetEntity(pid);
	if (type(p) ~= "table" or type(p.theVehicle) ~= "table") then return; end
	local v = p.theVehicle;
	local seat;
	if (type(v.driverT) == "table" and v.driverT.entity == p) then seat = v.driverT;
	elseif (type(v.gunnerT) == "table" and v.gunnerT.entity == p) then seat = v.gunnerT;
	elseif (type(v.passengersTT) == "table" and v.passengerLimit) then
		for i = 1, v.passengerLimit do
			if (type(v.passengersTT[i]) == "table" and v.passengersTT[i].entity == p) then seat = v.passengersTT[i]; end
		end
	end
	if (not seat) then return; end
	if (type(g_CoopSavedSeat) ~= "table") then g_CoopSavedSeat = {}; end
	g_CoopSavedSeat[p:GetName()] = { vid = v.id, seat = seat, old = p, at = _time };
end

function Coop_TakeSavedSeat(v, p)
	local s = type(g_CoopSavedSeat) == "table" and g_CoopSavedSeat[p:GetName()];
	if (not s) then return nil; end
	g_CoopSavedSeat[p:GetName()] = nil;
	if (s.vid ~= v.id or _time - s.at > 60) then return nil; end
	if (s.seat.entity == s.old) then s.seat.entity = nil; end
	if (s.seat.entity) then return nil; end
	if (p.cnt) then p.cnt.use_pressed = nil; end
	p.lasttouchedvehicle = nil;
	s.seat.entity = p;
	Coop_CallAs(p, VC.AddUserT, { v, s.seat; n = 2 });
	if (p.theVehicle ~= v) then
		if (s.seat.entity == p) then s.seat.entity = nil; end
		return nil;
	end
	return 1;
end

function Coop_TakeSeat(vid, pid, nAboard, nActive)
	local v = System:GetEntity(vid);
	local p = System:GetEntity(pid);
	if (type(v) ~= "table" or type(p) ~= "table" or p.theVehicle or type(VC) ~= "table") then return 0; end
	if (type(v.driverT) ~= "table" or v.bParaglider or v.bExploded == 1) then return 0; end
	if (v.flipTime and v.flipTime > 0) then return 0; end
	if (VC.VehicleUsable and VC.VehicleUsable(v) == nil) then return 0; end
	if (Coop_TakeSavedSeat(v, p)) then return 4; end
	local t = nil;
	local kind = 0;
	-- The Buggy's minigun belongs to the driver. Its own seat (the 4th place) is
	-- given to the 4th player aboard; with fewer players the driver keeps the gun
	-- until somebody changes seats (sprint button, see Coop_GunSeat).
	if (Coop_IsGunCar(v) and v.driverT.entity and type(nAboard) == "number" and type(nActive) == "number"
		and nActive >= 4 and nAboard >= 3) then
		local g = Coop_GunSeat(v);
		if (g and (not g.entity)) then
			t = g;
			kind = 3;
		end
	end
	if ((not t) and type(v.gunnerT) == "table" and (not v.gunnerT.entity) and v.gunnerT ~= v.driverT and not v.CoopGunSeat) then
		t = v.gunnerT;
		kind = 1;
	end
	if ((not t) and type(v.passengersTT) == "table" and v.passengerLimit) then
		-- a free seat whose sitting pose nobody in it uses (seats sharing one
		-- pose put the bodies in one spot: the truck's bench, b139); none: they
		-- ride along instead
		local used = {};
		for i = 1, v.passengerLimit do
			local pt = v.passengersTT[i];
			if (type(pt) == "table" and pt.entity and pt.sit_anim) then used[pt.sit_anim] = 1; end
		end
		for i = 1, v.passengerLimit do
			local pt = v.passengersTT[i];
			if (type(pt) == "table" and (not pt.entity) and not (pt.sit_anim and used[pt.sit_anim])) then
				t = pt;
				kind = 2;
				break;
			end
		end
	end
	if (not t) then return 0; end
	if (p.cnt) then p.cnt.use_pressed = nil; end
	p.lasttouchedvehicle = nil;
	t.entity = p;
	VC.AddUserT(v, t);
	if (p.theVehicle ~= v) then
		-- the game did not seat them after all
		if (t.entity == p) then t.entity = nil; end
		return 0;
	end
	return kind;
end

---------------------------------------------------------------------------
-- Enemies fight back against whoever hurts them (the game's behaviours only
-- turned to the shooter when it was player 1).

function Coop_PatchAI()
	if (type(AIBehaviour) ~= "table") then return; end
	local n = 0;
	for name, b in AIBehaviour do
		if (type(b) == "table" and (not b.CoopPatched) and type(b.OnKnownDamage) == "function") then
			b.CoopPatched = 1;
			b.OnKnownDamage = Coop_MakeAs(b.OnKnownDamage, 3);
			n = n + 1;
		end
	end
	if (n > 0) then Coop_Log("level scripts: "..n.." enemy behaviours fight back against players 2-4"); end
	Coop_PatchAILog();
	Coop_PatchAITarget("ChimpIdle", "SEEK_JUMP_ANCHOR");
	Coop_PatchAITarget("Car_patrol", "OnPlayerSeen");
	local ci = AIBehaviour.Car_idle;
	if (type(ci) == "table" and (not ci.CoopSeatPatched) and type(ci.PLAYER_ENTERED) == "function") then
		ci.CoopSeatPatched = 1;
		Coop_CarIdle_Orig = ci.PLAYER_ENTERED;
		ci.PLAYER_ENTERED = Coop_CarIdle_PlayerEntered;
		Coop_Log("level scripts: a car keeps its passengers when players 2-4 take a seat");
	end
end

-- Val's vehicle never hurts the player it bumps; the same for players 2-4.
function Coop_PatchPlayerCollision()
	if (type(BasicPlayer) ~= "table" or type(BasicPlayer.Server_EventHandler) ~= "table" or (not ScriptEvent_PhysCollision)) then return; end
	local h = BasicPlayer.Server_EventHandler;
	if (h.CoopPatched or type(h[ScriptEvent_PhysCollision]) ~= "function") then return; end
	h.CoopPatched = 1;
	Coop_PhysColl_Orig = h[ScriptEvent_PhysCollision];
	h[ScriptEvent_PhysCollision] = Coop_PlayerPhysCollision;
end

function Coop_PlayerPhysCollision(self, Params)
	if (g_CoopOn == 1 and self ~= _localplayer and Coop_Slot(self) and type(Params) == "table") then
		local c = Params.collider;
		if (type(c) == "table" and c.IsVehicle == 1 and type(c.driverT) == "table" and c.driverT.entity
			and c.driverT.entity.Properties and c.driverT.entity.Properties.special == 1) then
			return;
		end
	end
	return Coop_PhysColl_Orig(self, Params);
end

-- Flashbang in splitscreen: the game's white-out is one full-screen effect
-- for its local player; each player who sees the flash gets a white fade in
-- their own view instead (CCoopManager draws g_CoopFlashN until its end time).
function Coop_FlashExplode(self)
	-- (a joined PC is told by the host when its player is blinded)
	if (g_CoopNetRole == 2) then self:DrawObject(0, 0); return; end
	if (g_CoopOn ~= 1 or type(g_CoopSlots) ~= "table" or (not PlayerCanSee)) then
		return Coop_Flash_Orig(self);
	end
	self:DrawObject(0, 0);
	for id, slot in g_CoopSlots do
		local p = System:GetEntity(id);
		if (type(p) == "table" and p.cnt and p.cnt.health and p.cnt.health > 0) then
			local see = PlayerCanSee(self, p, 0.3);
			if (see and see > 0) then
				local len = see * (self.flashTime or 10);
				local endt = _time + len;
				local old = getglobal("g_CoopFlash"..slot);
				if ((not old) or old < endt) then
					setglobal("g_CoopFlash"..slot, endt);
					setglobal("g_CoopFlashLen"..slot, len);
				end
				Coop_Log("flashbang: player "..slot.." blinded for "..sprintf("%.1f", len).." s");
			end
		end
	end
end

-- Binoculars (0) and heat goggles (1) in a co-op game: the game's are one
-- full-screen layer, so the request goes to CCoopManager (per view).
function Coop_MakeItemSwitch(f, item)
	return function(self)
		-- (playing along on another PC's game: our own player there)
		if (g_CoopNetRole == 2 and self == _localplayer) then
			g_CoopGadgetReq = 10 + %item;
			return;
		end
		if (g_CoopOn == 1) then
			local s = Coop_Slot(self);
			if (s) then
				g_CoopGadgetReq = s * 10 + %item;
				return;
			end
		end
		return %f(self);
	end
end

-- The game's binocular picture (mask, compass, zoom, range) in one view,
-- for the player with that id (drawn in their view's HUD pass).
function Coop_DrawBinoculars(id, factor)
	local p = System:GetEntity(id);
	if (type(p) ~= "table" or type(Binoculars) ~= "table" or (not Binoculars.TID_Background)) then return; end
	if (Binoculars.TID_Compass) then
		local u = (-p:GetAngles().z + 217) / 360 + 0.27;
		System:DrawImageColorCoords(Binoculars.TID_Compass, 401, 185, 60, 16, 4, 1, 1, 1, 1, u - 0.04, 1, u + 0.04, 0);
	end
	System:DrawImage(Binoculars.TID_Background, 0, 0, 800, 600, 4);
	Game:SetHUDFont("radiosta", "binozoom");
	Game:WriteHudString(50, 292, format("%02dX", factor), 0.0, 1, 0.9, 0.5, 15, 15);
	local pt = nil;
	if (p.cnt and p.cnt.GetViewIntersection) then pt = p.cnt:GetViewIntersection(); end
	if (pt) then
		Game:WriteHudString(400, 232, format("%07.2fm", pt.len * 1.5), 0.0, 1, 0.9, 0.5, 15, 15);
	else
		Game:WriteHudString(400, 232, "----.--m", 0.0, 1, 0.9, 0.5, 15, 15);
	end
end

-- Heat goggles in one split view: the game's heat shaders (as HeatVision
-- and BasicPlayer.ProcessPlayerEffects set them on other people) on the
-- people within 80 m, for this view's drawing only; on = 0 puts back each
-- one's own look (BasicPlayer.SetPlayerEffect).
function Coop_HeatBodies(id, on)
	if (on == 1) then
		g_CoopHeatList = {};
		local me = System:GetEntity(id);
		if (type(me) ~= "table" or (not me.GetPos)) then return; end
		local t = {};
		Game:GetPlayerEntitiesInRadius(me:GetPos(), 80, t, 1);
		if (type(t) ~= "table") then return; end
		for i, cell in t do
			local e = cell.pEntity;
			if (type(e) == "table" and e ~= me and e.SetShader and e.SetSecondShader) then
				e:SetShader("", 4);
				e:SetShader("TemplCryVision_Mask", 0);
				e:SetSecondShader("TemplCryVision", 2);
				local h = 0.5;
				if (e.fBodyHeat) then h = e.fBodyHeat + 0.4; end
				if (h > 0.85) then h = 0.85; end
				if (e.SetShaderFloat) then e:SetShaderFloat("BodyHeat", h, 0, 0); end
				tinsert(g_CoopHeatList, e);
			end
		end
	else
		if (type(g_CoopHeatList) ~= "table") then return; end
		for i = 1, getn(g_CoopHeatList) do
			local e = g_CoopHeatList[i];
			if (type(e) == "table" and e.SetShader) then
				if (BasicPlayer and BasicPlayer.SetPlayerEffect and type(e.pEffectStack) == "table" and getn(e.pEffectStack) > 0) then
					BasicPlayer.SetPlayerEffect(e);
					if (BasicPlayer.UpdatePlayerEffectParams) then BasicPlayer.UpdatePlayerEffectParams(e); end
				else
					e:SetShader("", 4);
					e:SetSecondShader("", 4);
				end
			end
		end
		g_CoopHeatList = nil;
	end
end

-- Behaviours that check "is my target the player" (mutants jumping at the
-- player, patrol cars chasing a player in a vehicle): run as their target.
function Coop_AsTarget(f)
	return function(self, entity, a3, a4)
		if (g_CoopOn == 1 and type(entity) == "table" and entity.id) then
			local t = AI:GetAttentionTargetOf(entity.id);
			if (type(t) == "table" and Coop_Slot(t) and t ~= _localplayer) then
				return Coop_CallAs(t, %f, {self, entity, a3, a4});
			end
		end
		return %f(self, entity, a3, a4);
	end
end

function Coop_PatchAITarget(bname, sname)
	local b = AIBehaviour[bname];
	if (type(b) ~= "table" or type(b[sname]) ~= "function") then return; end
	if (not b.CoopTargetPatched) then b.CoopTargetPatched = {}; end
	if (b.CoopTargetPatched[sname]) then return; end
	b.CoopTargetPatched[sname] = 1;
	b[sname] = Coop_AsTarget(b[sname]);
	Coop_Log("level scripts: "..bname.." "..sname.." also for players 2-4");
end

-- An enemy car throws everybody out when someone other than the player or
-- Val takes the driver's or gunner's seat; players 2-4 count as the player.
function Coop_SeatIsFoe(t)
	if (type(t) ~= "table" or (not t.entity)) then return nil; end
	local e = t.entity;
	if (e == _localplayer or Coop_Slot(e)) then return nil; end
	if (e.Properties and e.Properties.special == 1) then return nil; end
	return 1;
end

function Coop_CarIdle_PlayerEntered(self, entity, sender)
	if (g_CoopOn ~= 1) then return Coop_CarIdle_Orig(self, entity, sender); end
	if (Coop_SeatIsFoe(entity.driverT) or Coop_SeatIsFoe(entity.gunnerT)) then
		entity:SelectPipe(0, "c_brake");
		entity:DropPeople();
	end
end

---------------------------------------------------------------------------
-- Team items: key cards, mission objects and explosives are shared. A
-- change any player makes (picking up, using up) goes to everybody.

function Coop_CopyFlags(t)
	local r = {};
	if (type(t) == "table") then for k, v in t do r[k] = v; end end
	return r;
end

function Coop_CountExpl(t)
	local n = 0;
	if (type(t) == "table") then for k, v in t do if (v ~= 0) then n = n + 1; end end end
	return n;
end

function Coop_SyncFlags(ps, n, field, shared)
	local old = Coop_CopyFlags(shared);
	for i = 1, n do
		local t = ps[i][field];
		if (type(t) == "table") then
			for k, v in t do
				if (v ~= old[k]) then shared[k] = v; end
			end
		end
	end
end

-- Binoculars (B), flashlight (F) and heat goggles (C) lie in a level once: who
-- picks them up gets them for the whole team.
function Coop_HasGear(p, g)
	local v = nil;
	if (g == "C") then
		if (type(p.items) == "table") then v = p.items.heatvisiongoggles; end
	elseif (p.cnt) then
		if (g == "B") then v = p.cnt.has_binoculars; else v = p.cnt.has_flashlight; end
	end
	if (v and v ~= 0) then return 1; end
	return nil;
end

function Coop_GiveGear(p, g)
	if (Coop_HasGear(p, g)) then return; end
	if (g == "C") then
		if (type(p.items) ~= "table") then p.items = {}; end
		p.items.heatvisiongoggles = 1;
		if (p.MaxEnergy) then p.Energy = p.MaxEnergy; p.EnergyChanged = 1; end
	elseif (p.cnt) then
		if (g == "B") then p.cnt:GiveBinoculars(1); else p.cnt:GiveFlashLight(1); end
	end
end

function Coop_SyncGear(ps, n)
	for g, name in Coop_GearNames do
		local who = nil;
		for i = 1, n do if (Coop_HasGear(ps[i], g)) then who = ps[i]; end end
		if (who) then
			for i = 1, n do
				if (not Coop_HasGear(ps[i], g)) then
					Coop_GiveGear(ps[i], g);
					Coop_Log("team gear: "..name.." for P"..tostring(Coop_Slot(ps[i])).." (P"..tostring(Coop_Slot(who)).." has it)");
				end
			end
		end
	end
end
Coop_GearNames = { B = "binoculars", F = "flashlight", C = "heat goggles" };

function Coop_SyncItems()
	if (g_CoopOn ~= 1 or type(g_CoopSlots) ~= "table") then return; end
	local ps = {};
	local n = 0;
	local p1 = nil;
	for id, slot in g_CoopSlots do
		local p = System:GetEntity(id);
		if (p and type(p.keycards) == "table" and type(p.objects) == "table" and type(p.explosives) == "table") then
			n = n + 1;
			ps[n] = p;
			if (slot == 1) then p1 = p; end
		end
	end
	if (n < 2) then return; end
	if (g_CoopInvReset == 1 or type(g_CoopInv) ~= "table") then
		-- a start, load or join: everybody gets player 1's items
		g_CoopInvReset = 0;
		g_CoopInvSeen = {};
		local src = p1;
		if (not src) then src = ps[1]; end
		g_CoopInv = { keycards = Coop_CopyFlags(src.keycards), objects = Coop_CopyFlags(src.objects), expl = Coop_CountExpl(src.explosives) };
	else
		-- someone new (joined, or came back with a new body) has empty pockets: that
		-- is nothing the team used up, they are given what the team has (and keep what
		-- they picked up in their first second)
		if (type(g_CoopInvSeen) ~= "table") then g_CoopInvSeen = {}; end
		for i = 1, n do
			local p = ps[i];
			if (not g_CoopInvSeen[p.id]) then
				for k, v in g_CoopInv.keycards do if (not p.keycards[k]) then p.keycards[k] = v; end end
				for k, v in g_CoopInv.objects do if (not p.objects[k]) then p.objects[k] = v; end end
				local e = {};
				for j = 1, g_CoopInv.expl + Coop_CountExpl(p.explosives) do e[j] = 1; end
				p.explosives = e;
				Coop_Log("team items: P"..tostring(Coop_Slot(p)).." is new, given the team's ("..g_CoopInv.expl.." explosives)");
			end
		end
		Coop_SyncFlags(ps, n, "keycards", g_CoopInv.keycards);
		Coop_SyncFlags(ps, n, "objects", g_CoopInv.objects);
		local t = g_CoopInv.expl;
		for i = 1, n do t = t + (Coop_CountExpl(ps[i].explosives) - g_CoopInv.expl); end
		if (t < 0) then t = 0; end
		if (t > 4) then t = 4; end
		if (t ~= g_CoopInv.expl) then Coop_Log("team explosives: "..g_CoopInv.expl.." -> "..t); end
		g_CoopInv.expl = t;
	end
	for i = 1, n do
		local p = ps[i];
		for k, v in g_CoopInv.keycards do p.keycards[k] = v; end
		for k, v in g_CoopInv.objects do p.objects[k] = v; end
		if (Coop_CountExpl(p.explosives) ~= g_CoopInv.expl) then
			local e = {};
			for j = 1, g_CoopInv.expl do e[j] = 1; end
			p.explosives = e;
		end
	end
	g_CoopInvSeen = {};
	for i = 1, n do g_CoopInvSeen[ps[i].id] = 1; end
	Coop_SyncGear(ps, n);
end

-- Once a second in a co-op game (CCoopManager::UpdateLevelScripts).
function Coop_LevelTick()
	Coop_PatchMission();
	Coop_PatchVLayers();
	Coop_PatchVC();
	Coop_PatchAI();
	for name, v in Coop_TriggerClasses do Coop_PatchClass(name); end
	Coop_PatchClass("DamageArea");
	Coop_PatchClass("ProximityDamage");
	Coop_PatchClass("Waypoint");
	Coop_PatchClass("MountedWeaponMG");
	Coop_PatchClass("MountedWeaponMortar");
	Coop_PatchClass("MountedWeaponVehicle");
	Coop_PatchClass("Player");
	Coop_WatchTick();
	Coop_LeadTick();
	Coop_LeadLate();
	Coop_EscortBlind();
	Coop_EscortTick();
	Coop_ProbeTick();
	Coop_PatchBoatTouch();
	Coop_OutsideTick();
end

-- USE by a player 2-4 next to a beached boat: push it, as player 1 does by
-- holding USE against it (the game pushes only while its player's use key is
-- down during the contact). Returns 1 if pushed.
function Coop_PushNearby(id)
	local me = System:GetEntity(id);
	if (type(me) ~= "table" or (not me.GetPos)) then return 0; end
	-- (GetPos gives the same table every call: copy it)
	local p0 = me:GetPos();
	local mp = { x = p0.x, y = p0.y, z = p0.z };
	local best = nil;
	local bd = 36;
	local near = nil;
	local list = System:GetEntities();
	if (type(list) ~= "table") then return 0; end
	for i, e in list do
		if (type(e) == "table" and e ~= me and e.CanBePushed and e.GetPos) then
			local ep = e:GetPos();
			local dx = ep.x - mp.x;
			local dy = ep.y - mp.y;
			local d = dx * dx + dy * dy;
			if (d < bd) then
				near = e;
				if (e:CanBePushed()) then
					best = e;
					bd = d;
				end
			end
		end
	end
	if (not best) then
		if (near and Game.CoopTrack) then Game:CoopTrack("push: "..tostring(near:GetName()).." is near but can't be pushed (in water or wrecked)"); end
		if ((not near) and Game.CoopTrack) then Game:CoopTrack("push: no boat within 6 m"); end
		return 0;
	end
	-- touching it, as the game asks of player 1
	if (PointInsideBBox and (not PointInsideBBox({ x = mp.x, y = mp.y, z = mp.z + 1 }, best, 2.0))) then
		if (Game.CoopTrack) then Game:CoopTrack("push: "..tostring(best:GetName()).." is "..format("%.1f", sqrt(bd)).." m away, go up to it"); end
		return 0;
	end
	-- towards the nearest water (8 directions, 3 then 6 m out from the boat);
	-- with no water found, away from the player. About a metre or two per tap.
	local b0 = best:GetPos();
	local bp = { x = b0.x, y = b0.y, z = b0.z };
	local dx = bp.x - mp.x;
	local dy = bp.y - mp.y;
	local len = sqrt(dx * dx + dy * dy);
	if (len < 0.1) then return 0; end
	dx = dx / len;
	dy = dy / len;
	local how = "away from the player";
	do
		local found = nil;
		local wl = Game:GetWaterHeight(bp);
		for r = 1, 2 do
			for k = 0, 7 do
				if (not found) then
					local a = k * 3.14159 / 4;
					local wx = cos(a * 57.2958);
					local wy = sin(a * 57.2958);
					local pt = { x = bp.x + wx * 3 * r, y = bp.y + wy * 3 * r, z = bp.z };
					-- water there: the ground lies under the water's surface
					local te = System:GetTerrainElevation(pt);
					if (wl and te and te < wl - 0.2) then
						found = 1;
						dx = wx;
						dy = wy;
						how = "towards the water ("..(3 * r).." m)";
					end
				end
			end
		end
	end
	local power = best:CanBePushed();
	if ((not power) or power <= 0) then power = 90; end
	power = power * 1.7;
	best:AddImpulseObj({ x = dx, y = dy, z = 0.3 }, power);
	if (Game.CoopTrack) then Game:CoopTrack("pushed "..tostring(best:GetName()).." for a player 2-4 from "..format("%.1f", len).." m, "..how.." (power "..tostring(power)..")"); end
	return 1;
end

-- USE by a player 2-4 next to a vehicle a friendly character drives (Val's
-- forklift in Factory): its id, to ride along on it, or 0. Friendly = same
-- species as the player, or Val.
function Coop_FriendlyRide(id, range)
	local me = System:GetEntity(id);
	if (type(me) ~= "table") then return 0; end
	local p0 = me:GetPos();
	local mp = { x = p0.x, y = p0.y, z = p0.z };
	local mySpecies = 0;
	if (type(me.Properties) == "table" and me.Properties.species) then mySpecies = me.Properties.species; end
	local list = System:GetEntities();
	if (type(list) ~= "table") then return 0; end
	local best = 0;
	local bd = range * range;
	for i, e in list do
		if (type(e) == "table" and type(e.driverT) == "table" and (not e.driverT.entity) and e.GetPos and Game.CoopTrack) then
			local ep = e:GetPos();
			local ddn = (ep.x - mp.x) * (ep.x - mp.x) + (ep.y - mp.y) * (ep.y - mp.y);
			-- (only one that nobody can drive: in Regulator and Archive USE gives the wheel, run 366)
			local isFork = (type(e.fileModelDead) == "string" and strfind(strlower(e.fileModelDead), "forklift") and type(e.Properties) == "table" and e.Properties.bUsable == 0);
			if (ddn < range * range and isFork) then
				-- Val's forklift moves on its own path with nobody in the seat:
				-- ride it anyway (the game did not seat this player in it)
				if (best == 0 or ddn < bd) then
					best = e.id;
					bd = ddn;
					Game:CoopTrack("ride: "..tostring(e:GetName()).." has nobody in the driver's seat, riding on it anyway");
				end
			end
		end
		if (type(e) == "table" and type(e.driverT) == "table" and type(e.driverT.entity) == "table" and e.GetPos) then
			local d = e.driverT.entity;
			local ep = e:GetPos();
			local dx = ep.x - mp.x;
			local dy = ep.y - mp.y;
			local dd = dx * dx + dy * dy;
			if (dd < bd and d.ai) then
				local sp = nil;
				if (type(d.Properties) == "table") then sp = d.Properties.species; end
				local nm = "";
				if (d.GetName) then nm = strlower(tostring(d:GetName())); end
				if (sp == mySpecies or strfind(nm, "val")) then
					best = e.id;
					bd = dd;
				elseif (Game.CoopTrack) then
					Game:CoopTrack("ride: "..tostring(e:GetName()).." driven by "..nm.." (species "..tostring(sp).."), not friendly");
				end
			end
		end
	end
	return best;
end

-- Volcano mutants (Fast) never attacked in build 102: log what their
-- behaviours receive (first 6 of each signal) to find where it stops.
Coop_AILogCount = {};
function Coop_PatchAILog()
	local names = { "FastAttack", "FastIdle", "FastAlert", "FastInterested" };
	for i = 1, getn(names) do
		local bn = names[i];
		local b = AIBehaviour[bn];
		if (type(b) == "table" and (not b.CoopLogPatched)) then
			b.CoopLogPatched = 1;
			for k, f in b do
				if (type(f) == "function") then
					b[k] = Coop_MakeAILog(bn.."."..k, f);
				end
			end
		end
	end
end

function Coop_MakeAILog(tag, f)
	return function(self, entity, a, b, c)
		local n = Coop_AILogCount[%tag] or 0;
		if (n < 6 and Game.CoopTrack) then
			Coop_AILogCount[%tag] = n + 1;
			local nm = "?";
			if (type(entity) == "table" and entity.GetName) then nm = entity:GetName(); end
			local t = nil;
			if (type(entity) == "table" and entity.id and AI and AI.GetAttentionTargetOf) then t = AI:GetAttentionTargetOf(entity.id); end
			local tn = tostring(t);
			if (type(t) == "table" and t.GetName) then tn = t:GetName(); end
			Game:CoopTrack("AI "..%tag.." on "..tostring(nm)..", target "..tn);
		end
		return %f(self, entity, a, b, c);
	end
end

function Coop_PatchVehicleDamage(t)
	if (type(t.OnDamage) ~= "function" or t.CoopGodPatched) then return; end
	t.CoopGodPatched = 1;
	local orig = t.OnDamage;
	t.OnDamage = function(self, hit)
		if (g_CoopGod == 1 and Coop_VehicleHasPlayer(self)) then return; end
		return %orig(self, hit);
	end
end

g_CoopHeliHit = {};
Coop_NoShooter = {};   -- (not nil: that would equal the empty gunner seat, which takes no damage)

function Coop_PatchHeliDamage(c)
	local t = c.Server;
	if (type(t.OnDamage) ~= "function" or t.CoopHeliPatched) then return; end
	t.CoopHeliPatched = 1;
	local orig = t.OnDamage;
	t.OnDamage = function(self, hit)
		local slot = nil;
		if (type(hit) == "table" and type(hit.shooter) == "table" and hit.shooter.id and type(g_CoopSlots) == "table") then slot = g_CoopSlots[hit.shooter.id]; end
		if (not slot or type(self.damage) ~= "number" or not hit.damage) then return %orig(self, hit); end
		local was, dmg = self.damage, hit.damage;
		if (g_CoopDmgMul) then hit.damage = dmg * g_CoopDmgMul; end
		if (not hit.explosion) then hit.damage = hit.damage * Coop_HeliBullets(self); end
		-- (the game takes no damage from a shooter with a machete in hand, also when it is
		-- their rocket that hits: they may have changed weapon while it flew)
		local by = hit.shooter;
		if (hit.explosion) then hit.shooter = Coop_NoShooter; end
		local r = %orig(self, hit);
		hit.shooter = by;
		hit.damage = dmg;
		Coop_HeliNote(self, slot, was, hit);
		return r;
	end
	if (type(c.Event_IsDead) == "function") then
		local dead = c.Event_IsDead;
		c.Event_IsDead = function(self, params)
			if (g_CoopOn == 1) then
				local w = g_CoopHeliHit[self.id];
				local by = "";
				if (w) then by = ", last hit by P"..tostring(w.slot); end
				Coop_Log("KILL: "..tostring(self:GetName()).." shot down or blown up"..by..", damage "..format("%.0f", self.damage or 0));
			end
			return %dead(self, params);
		end
	end
end

-- Boat can only be finished by shooting down its helicopter, whose level setting
-- makes bullets nearly harmless (0.003). The one launcher is gone once the ship blows
-- up, so a team without a launcher and rockets could never finish the level: their
-- bullets then count ten times (about 40 rifle hits until it backs off).
function Coop_HeliBullets(v)
	if (g_CoopOn ~= 1 or type(v.Properties) ~= "table") then return 1; end
	local k = tonumber(v.Properties.fDmgScaleBullet) or 1;
	if (k <= 0 or k >= 0.03) then return 1; end
	if (Coop_TeamHasRockets()) then return 1; end
	if (not v.coop_bulletsSaid) then
		v.coop_bulletsSaid = 1;
		Coop_Log(tostring(v:GetName())..": nobody has a rocket launcher with rockets, bullets do more damage to it");
	end
	return 0.03 / k;
end

function Coop_TeamHasRockets()
	for id, slot in g_CoopSlots do
		local p = System:GetEntity(id);
		if (type(p) == "table" and p.cnt and (p.cnt.health or 0) > 1 and type(p.Ammo) == "table") then
			local n, own = Coop_Weapons(p);
			if (own["RL"]) then
				local have, where = Coop_AmmoNow(p, "Rocket");
				if ((have or 0) > 0 or (where == "hand" and (p.cnt.ammo_in_clip or 0) > 0)) then return 1; end
			end
		end
	end
	return nil;
end

-- One line when a player's hits did something, at most two a second.
function Coop_HeliNote(v, slot, was, hit)
	local w = g_CoopHeliHit[v.id];
	if (not w) then w = { from = was, at = -100 }; g_CoopHeliHit[v.id] = w; end
	w.slot = slot;
	if (v.damage <= was) then return; end
	if (_time < w.at) then w.at = -100; end
	local p = v.Properties;
	local low = tonumber(p.max_damageattack) or 0;
	local max = tonumber(p.max_health) or 0;
	local turn = (was <= low and v.damage > low) or (was <= max and v.damage > max);
	if (not turn and _time - w.at < 0.5) then return; end
	local how = "bullet";
	if (hit.explosion) then how = "explosion"; end
	Coop_Log("hit: P"..slot.." hit "..tostring(v:GetName()).." ("..how.."): damage "..format("%.1f", w.from).." -> "..format("%.1f", v.damage).." (backs off over "..low..", down over "..max..")");
	w.from = v.damage;
	w.at = _time;
end

function Coop_VehicleHasPlayer(v)
	if (type(g_CoopSlots) ~= "table") then return nil; end
	local seats = { v.driverT, v.gunnerT };
	for i = 1, 2 do
		local s = seats[i];
		if (type(s) == "table" and type(s.entity) == "table" and g_CoopSlots[s.entity.id]) then return 1; end
	end
	if (type(v.passengersTT) == "table") then
		for i, s in v.passengersTT do
			if (type(s) == "table" and type(s.entity) == "table" and g_CoopSlots[s.entity.id]) then return 1; end
		end
	end
	if (type(g_CoopRideVehicles) == "table" and g_CoopRideVehicles[v.id]) then return 1; end
	return nil;
end

-- Why a player can't get into a vehicle near them (the game's own checks in
-- VC:OnContactServerT, in order), for the tracker.
function Coop_VehicleEntryWhy(id, tag)
	local p = System:GetEntity(id);
	if (type(p) ~= "table" or (not Game.CoopTrack)) then return; end
	local p0 = p:GetPos();
	local mp = { x = p0.x, y = p0.y, z = p0.z };
	local list = System:GetEntities();
	if (type(list) ~= "table") then return; end
	local n = 0;
	for i, v in list do
		if (type(v) == "table" and type(v.driverT) == "table" and v.GetPos and n < 4) then
			local vp = v:GetPos();
			local dd = (vp.x - mp.x) * (vp.x - mp.x) + (vp.y - mp.y) * (vp.y - mp.y);
			if (dd < 36) then
				n = n + 1;
				local why = "ok";
				if (v.bExploded == 1) then why = "a wreck";
				elseif (p.current_mounted_weapon) then why = "on a mounted gun";
				elseif (v.flipTime and v.flipTime > 0) then why = "vehicle flipped ("..tostring(v.flipTime)..")";
				elseif (p.theVehicle) then why = "player still marked in a vehicle: "..tostring(p.theVehicle.GetName and p.theVehicle:GetName());
				elseif (p.outOfVehicleTime and _time - p.outOfVehicleTime < 1) then why = "just got out";
				elseif (VC.VehicleUsable and VC.VehicleUsable(v) == nil) then why = "not usable (a boat out of water)";
				elseif (VC.CandidateVehicle and VC.CandidateVehicle(v, p.lasttouchedvehicle, p) == nil) then why = "another vehicle is closer: "..tostring(p.lasttouchedvehicle and p.lasttouchedvehicle.GetName and p.lasttouchedvehicle:GetName());
				elseif (VC.GetAvailablePosition and VC.GetAvailablePosition(v, p) == nil) then why = "no free seat";
					-- riding on it (players 2-4 next to a teammate's vehicle) needs them close
					if (sqrt(dd) > 6.5) then why = "no free seat, and too far to ride on it (within 6.5 m of its centre)"; else why = "no free seat (riding on it needs a teammate driving it)"; end
				elseif (v.PropertiesInstance and v.PropertiesInstance.bUsable == 0) then why = "level made it unusable";
				end
				local door = "";
				if (v.GetHelperPos and v.driverT.in_helper) then
					local h = v:GetHelperPos(v.driverT.in_helper);
					if (type(h) == "table" and h.x) then
						door = format(", driver's door %.1f m", sqrt((h.x - mp.x) * (h.x - mp.x) + (h.y - mp.y) * (h.y - mp.y)));
					end
				end
				Game:CoopTrack(tostring(tag)..": "..tostring(p:GetName()).." and "..tostring(v:GetName()).." ("..format("%.1f", sqrt(dd)).." m from its centre"..door.."): "..why);
			end
		end
	end
end

-- Where a player stands to get into seat n of a vehicle (1 = driver, 2 =
-- gunner, 3+ = passengers): the seat's "in" helper, where the game starts the
-- getting-in animation. Sets g_CoopDoorX/Y/Z, returns 1 if there is one.
function Coop_DoorSpot(vid, n)
	local v = System:GetEntity(vid);
	if (type(v) ~= "table" or type(v.driverT) ~= "table" or (not v.GetHelperPos)) then return 0; end
	g_CoopIsVehicle = 1;
	-- a vehicle the level made unusable (Factory/Swamp forklifts, bUsable 0:
	-- nobody can drive it, in single player too): beside it, never inside its frame
	if (type(v.Properties) == "table" and v.Properties.bUsable == 0) then g_CoopUnusable = 1; return 0; end
	local seats = { v.driverT };
	if (type(v.gunnerT) == "table" and v.gunnerT ~= v.driverT) then tinsert(seats, v.gunnerT); end
	if (type(v.passengersTT) == "table") then
		for i = 1, getn(v.passengersTT) do
			if (type(v.passengersTT[i]) == "table") then tinsert(seats, v.passengersTT[i]); end
		end
	end
	local t = seats[n];
	if (type(t) ~= "table" or (not t.in_helper)) then return 0; end
	local h = v:GetHelperPos(t.in_helper);
	if (type(h) ~= "table" or (not h.x)) then return 0; end
	g_CoopDoorX = h.x;
	g_CoopDoorY = h.y;
	g_CoopDoorZ = h.z;
	return 1;
end

-- USE by a player 2-4 next to a vehicle the game did not put them in (far from
-- player 1 the game's contact never saw their USE): the game's own entry
-- (VC:OnContactServerT) is run for them with USE held. 1 = got in.
function Coop_EnterNearby(id)
	local p = System:GetEntity(id);
	if (type(p) ~= "table" or type(p.cnt) ~= "table" or p.theVehicle or type(VC) ~= "table" or (not VC.OnContactServerT)) then return 0; end
	local p0 = p:GetPos();
	local mp = { x = p0.x, y = p0.y, z = p0.z };
	local best = nil;
	local bd = 100;
	local list = System:GetEntities();
	if (type(list) ~= "table") then return 0; end
	for i, v in list do
		-- (a glider counts as taken only if its pilot is really on it: the driver
		-- table can be shared between the level's glider and our copies, build
		-- 130: P4 found "nothing usable" beside a free copy)
		local taken = type(v) == "table" and v.bParaglider and type(v.driverT) == "table" and type(v.driverT.entity) == "table" and v.driverT.entity.theVehicle == v;
		-- (a buggy blown to pieces stays in the level, hidden: whoever pressed USE there
		-- got into it and could not get out, run 351, Pier)
		if (type(v) == "table" and type(v.driverT) == "table" and v.GetPos and not taken and v.bExploded ~= 1) then
			local vp = v:GetPos();
			local d = (vp.x - mp.x) * (vp.x - mp.x) + (vp.y - mp.y) * (vp.y - mp.y);
			local near = d < 9;
			if (v.bParaglider and d < 20) then near = 1; end   -- gliders: 4.5 m (copies stand 3 m apart and slide a little)
			if ((not near) and PointInsideBBox) then near = PointInsideBBox({ x = mp.x, y = mp.y, z = mp.z + 1 }, v, 1.5); end
			if (near and d < bd) then
				best = v;
				bd = d;
			end
		end
	end
	if (not best) then return Coop_MountNearby(p, mp); end
	if (best.PropertiesInstance and best.PropertiesInstance.bUsable == 0) then return 0; end
	p.cnt.use_pressed = 1;
	p.lasttouchedvehicle = nil;
	if (best.bParaglider and type(best.OnContactServer) == "function") then
		-- a glider: its own entry (lifts it for the take-off), as that player
		Coop_CallAs(p, best.OnContactServer, { best, p; n = 2 });
	else
		VC.OnContactServerT(best, p);
	end
	p.cnt.use_pressed = nil;
	if (p.theVehicle) then
		if (Game.CoopTrack) then Game:CoopTrack(tostring(p:GetName()).." got into "..tostring(best:GetName()).." (the game's entry run for them)"); end
		return 1;
	end
	return 0;
end

-- Tester tool (cvar coop_event "EntityName EventName"): run a level entity's
-- event as player 1, e.g. fire a trigger to skip ahead in a mission.
function Coop_FireEvent(name, ev)
	if (not Game.CoopTrack) then return; end
	-- "Mission NAME": the level script's own Event_NAME
	if (name == "Mission") then
		if (type(Mission) == "table" and type(Mission["Event_"..ev]) == "function") then
			Game:CoopTrack("event: level script "..ev);
			Mission["Event_"..ev](Mission);
		else
			Game:CoopTrack("event: the level script has no event "..ev);
		end
		return;
	end
	local e = System:GetEntityByName(name);
	if (type(e) ~= "table") then
		Game:CoopTrack("event: no entity named '"..tostring(name).."' (coop_find lists names)");
		return;
	end
	-- "Event@2": as player 2 (a trigger they walked into)
	local as = nil;
	local at = strfind(ev, "@", 1, 1);
	if (at) then
		as = tonumber(strsub(ev, at + 1));
		ev = strsub(ev, 1, at - 1);
	end
	if (strsub(ev, 1, 7) == "signal:") then
		local sig = strsub(ev, 8);
		local filt = SIGNALFILTER_SENDER; if (filt == nil) then filt = 0; end
		AI:Signal(filt, 1, sig, e.id);
		Game:CoopTrack("event: AI signal "..sig.." sent to "..name);
		return;
	end
	if (strsub(ev, 1, 5) == "move:") then
		local x, y, z;
		local rest = strsub(ev, 6);
		local a, b, sx, sy, sz = strfind(rest, "([%-%d%.]+)[ ,]+([%-%d%.]+)[ ,]+([%-%d%.]+)");
		if (sx) then
			e:SetPos({ x = tonumber(sx), y = tonumber(sy), z = tonumber(sz) });
			Game:CoopTrack("event: "..name.." moved to "..sx.." "..sy.." "..sz);
		else
			Game:CoopTrack("event: move needs x y z, e.g. move:600 881.6 12.5");
		end
		return;
	end
	if (ev == "kill") then Coop_KillNamed(e, name, as); return; end
	if (ev == "hit") then
		-- one bullet of that player (chains, switches: things that react to a shot)
		local by = _localplayer;
		if (as and type(g_CoopSlots) == "table") then
			by = nil;
			for id, slot in g_CoopSlots do if (slot == as) then by = System:GetEntity(id); end end
		end
		if (type(by) ~= "table" or type(e.OnDamage) ~= "function") then Game:CoopTrack("hit: "..name.." does not react to shots, or no player "..tostring(as)); return; end
		local q = e:GetPos();
		Coop_CallAs(by, e.OnDamage, { e, { dir = { x = 0, y = 1, z = 0 }, pos = { x = q.x, y = q.y, z = q.z }, damage = 50, target = e, shooter = by,
			landed = 1, impact_force_mul_final = 5, impact_force_mul = 5, damage_type = "normal" }; n = 2 });
		Game:CoopTrack("hit: "..name.." shot by player "..tostring(Coop_Slot(by)));
		return;
	end
	if (ev == "watch") then
		if (type(e.cnt) ~= "table" and type(e.cnt) ~= "userdata") then Game:CoopTrack("event: "..name.." is not a character, nothing to watch"); return; end
		g_CoopWatch[name] = { at = -100, said = -100 };
		Game:CoopTrack("event: watching "..name.." (place, health and goal in the log)");
		return;
	end
	local f = e["Event_"..ev];
	if (ev == "?" or type(f) ~= "function") then
		local evs = "";
		for k, v in e do
			if (type(k) == "string" and type(v) == "function" and strsub(k, 1, 6) == "Event_") then
				evs = evs.." "..strsub(k, 7);
			end
		end
		Game:CoopTrack("event: "..name.." has no event '"..tostring(ev).."'; it has:"..evs);
		local pp = e:GetPos();
		local info = "event: "..name.." ("..tostring(e.type)..") at "..format("%.1f %.1f %.1f", pp.x, pp.y, pp.z);
		if (e.cnt and e.cnt.health) then info = info..", health "..tostring(e.cnt.health); end
		if (type(e.Properties) == "table") then
			info = info..", character "..tostring(e.Properties.aicharacter_character)..", behaviour "..tostring(e.Properties.aibehavior_behaviour)..", special "..tostring(e.Properties.special);
		end
		if (e.GetState) then info = info..", state "..tostring(e:GetState()); end
		info = info..", bActive "..tostring(e.bActive)..", isEnabled "..tostring(e.isEnabled);
		if (type(e.Properties) == "table") then info = info..", Properties.bEnabled "..tostring(e.Properties.bEnabled)..", bActive "..tostring(e.Properties.bActive); end
		Game:CoopTrack(info.." (also: signal:NAME, move:x y z)");
		return;
	end
	if (ev == "Enter" and Coop_TriggerOff(e)) then
		Game:CoopTrack("event: "..name.." is switched off, Enter does nothing (the level turns it on earlier in the mission; '"..name.." Enable' does it by hand)");
		return;
	end
	if (as and as > 1 and type(g_CoopSlots) == "table") then
		for id, slot in g_CoopSlots do
			local p = System:GetEntity(id);
			if (slot == as and type(p) == "table") then
				Coop_CallAs(p, f, {e, p; n = 2});
				Game:CoopTrack("event: "..name.." "..ev.." fired (as player "..as..")");
				return;
			end
		end
		Game:CoopTrack("event: no player "..as);
		return;
	end
	f(e, _localplayer);
	Game:CoopTrack("event: "..name.." "..ev.." fired (as player 1)");
end

-- Names and classes of entities near a player (diagnostics).
function Coop_NearbyNames(p, r, prefix)
	if (not Game.CoopTrack or type(p) ~= "table" or not p.GetPos) then return; end
	local p0 = p:GetPos();
	local mp = { x = p0.x, y = p0.y, z = p0.z };
	local list = System:GetEntities();
	if (type(list) ~= "table") then return; end
	local s = "";
	local n = 0;
	for i, v in list do
		if (type(v) == "table" and v.GetPos and v ~= p and n < 24) then
			local vp = v:GetPos();
			local dx = vp.x - mp.x; local dy = vp.y - mp.y; local dz = vp.z - mp.z;
			if (dx * dx + dy * dy + dz * dz < r * r) then
				local nm = "?";
				if (v.GetName) then nm = tostring(v:GetName()); end
				s = s..nm.." ("..tostring(v.type)..") ";
				n = n + 1;
			end
		end
	end
	Game:CoopTrack(prefix..s);
end

-- Friendly NPCs (Val and other escorts): hits by co-op players and deaths
-- are written to the tracker (a dead escort fails the mission).
function Coop_IsFriendlyNpc(t)
	if (type(t) ~= "table" or not t.cnt or not t.GetName) then return nil; end
	if (g_CoopSlots and g_CoopSlots[t.id]) then return nil; end
	if (t.type ~= "Player") then return nil; end
	local nm = strlower(tostring(t:GetName()));
	if (strfind(nm, "val")) then return 1; end
	if (type(t.Properties) == "table" and t.Properties.special == 1) then return 1; end
	return nil;
end

-- How a hit was done, for the tracker.
function Coop_HitHow(hit)
	local how = "";
	if (hit.explosion) then
		-- (blasts of co-op players have their owner, CreateExplosion in
		-- ScriptObjectGame.cpp; with no owner it was an enemy's or the level's)
		if (type(hit.shooter) ~= "table") then how = how..", explosion (not a co-op player's grenade: an enemy's or the level's)";
		else how = how..", explosion"; end
	end
	if (type(hit.target_material) == "table" and hit.target_material.type) then how = how..", body part "..tostring(hit.target_material.type); end
	if (hit.damage_type) then how = how..", type "..tostring(hit.damage_type); end
	if (type(hit.weapon) == "table") then
		local wn = hit.weapon.name; if (not wn and hit.weapon.GetName) then wn = hit.weapon:GetName(); end
		how = how..", weapon "..tostring(wn);
	end
	return how;
end

-- Hits on enemies and level characters (tracker): every kill with the name of
-- the dead and of who did it, hits by co-op players (at most four lines a
-- second per target, the hits between are counted), and hits on friendly NPCs.
Coop_HitAt = {};
function Coop_LogHit(t, hit, h0)
	if (not Game.CoopTrack or type(h0) ~= "number" or h0 <= 0 or not t.GetName) then return; end
	local h1 = t.cnt.health;
	local sh = hit.shooter;
	local slot = nil; if (type(sh) == "table" and sh.id and g_CoopSlots) then slot = g_CoopSlots[sh.id]; end
	local shn = "nobody";
	if (slot) then shn = "P"..slot;
	elseif (type(sh) == "table") then
		shn = "?";
		if (sh.GetName) then shn = tostring(sh:GetName()); end
		if (sh.ai) then shn = shn.." (AI)"; end
	end
	local friend = Coop_IsFriendlyNpc(t);
	local nm = tostring(t:GetName());
	local key = t.id; if (not key) then key = nm; end
	local dmg = tonumber(hit.damage); if (not dmg) then dmg = 0; end
	local tag = ""; if (friend) then tag = "friendly "; end
	if (h1 <= 0) then
		local q = t:GetPos();
		Coop_HitAt[key] = nil;
		if (slot and (not friend)) then Coop_Stat(slot, "kill"); end
		Game:CoopTrack("KILL: "..tag..nm.." killed by "..shn.." ("..format("%.0f", dmg).." damage"..Coop_HitHow(hit)..") at "..format("%.1f %.1f %.1f", q.x, q.y, q.z));
		return;
	end
	if (not slot and not (friend and h1 ~= h0)) then return; end
	local now = _time; if (type(now) ~= "number") then now = 0; end
	local w = Coop_HitAt[key];
	if (not w or w.by ~= shn) then w = { at = -100, n = 0, from = h0, by = shn }; Coop_HitAt[key] = w; end
	if (w.n == 0) then w.from = h0; end
	w.n = w.n + 1;
	if (now < w.at and w.at - now < 1) then return; end
	local many = ""; if (w.n > 1) then many = w.n.." hits, last "; end
	local none = ""; if (h1 == w.from) then none = " (nothing taken)"; end
	Game:CoopTrack("hit: "..shn.." hit "..tag..nm..": "..many..format("%.0f", dmg).." damage"..Coop_HitHow(hit)..", health "..format("%.0f", w.from).." -> "..format("%.0f", h1)..none);
	w.n = 0;
	w.at = now + 0.25;
end

-- Tester: "NAME kill" / "NAME kill@N": a deadly hit by player N through the
-- target's own damage handler, so the level reacts as to a real kill.
function Coop_KillNamed(e, name, as)
	local by = _localplayer;
	if (as and type(g_CoopSlots) == "table") then
		by = nil;
		for id, slot in g_CoopSlots do
			if (slot == as) then by = System:GetEntity(id); end
		end
	end
	if (type(by) ~= "table") then Game:CoopTrack("kill: no player "..tostring(as)); return; end
	if (e.hely and type(e.OnDamageServer) == "function" and type(e.damage) == "number") then
		-- a helicopter keeps its own damage and blows up on its next update
		if (e.bExploded == 1) then Game:CoopTrack("kill: "..name.." is already down"); return; end
		g_CoopHeliHit[e.id] = { from = e.damage, at = _time, slot = Coop_Slot(by) };
		e:OnDamageServer({ damage = 10000000, explosion = 1, shooter = Coop_NoShooter, damage_type = "normal", target = e });
		Game:CoopTrack("kill: "..name.." has damage "..format("%.0f", e.damage).." of "..tostring(e.Properties.max_health).." (by player "..tostring(Coop_Slot(by))..")");
		return;
	end
	if (not e.cnt or type(e.cnt.health) ~= "number" or type(e.Damage) ~= "function") then Game:CoopTrack("kill: "..name.." is not a character"); return; end
	if (g_CoopSlots and g_CoopSlots[e.id]) then Game:CoopTrack("kill: "..name.." is a player, use down:N"); return; end
	if (e.cnt.health <= 0) then Game:CoopTrack("kill: "..name.." is already dead"); return; end
	if (type(e.Properties) == "table" and e.Properties.bInvulnerable == 1) then
		Game:CoopTrack("kill: "..name.." is invulnerable now, a real player could not hurt them either (the level has to send MakeVulnerable first)");
		return;
	end
	local q = e:GetPos();
	local pos = { x = q.x, y = q.y, z = q.z + 1 };
	q = by:GetPos();
	local dx = pos.x - q.x; local dy = pos.y - q.y;
	local d = sqrt(dx * dx + dy * dy); if (d < 0.1) then dx = 1; dy = 0; d = 1; end
	local hit = { dir = { x = dx / d, y = dy / d, z = 0.1 }, damage = 100000, target = e, shooter = by, landed = 1,
		impact_force_mul_final = 5, impact_force_mul = 5, damage_type = "normal" };
	g_CoopTestKill = 1;   -- (god mode covers Valerie otherwise)
	Coop_CallAs(by, e.Damage, { e, hit; n = 2 });
	g_CoopTestKill = nil;
	local h = e.cnt.health;
	if (h > 0) then Game:CoopTrack("kill: "..name.." is still alive, health "..tostring(h).." (asleep or not activated by the level yet?)");
	else Game:CoopTrack("kill: "..name.." is dead (by player "..tostring(Coop_Slot(by))..")"); end
end

-- Escorts (Valerie by herself, others with "NAME watch"): place, health and
-- goal every 3 s while something changes, else every 30 s.
g_CoopWatch = { Valerie = { at = -100, said = -100 } };

-- Swamp and Factory: "she leads to point 2" and "to point 3" are two triggers on the
-- same way, each works once. With several players point 3 can go off first, and a
-- teammate coming later through the other one sent her back to point 2 for good.
function Coop_LeadBack()
	local e = System:GetEntityByName("Valerie");
	if (type(e) == "table" and type(e.Properties) == "table" and e.Properties.LEADING_COUNT == 3) then
		Coop_Log("Valerie: already on her way to point 3, not sent back to point 2");
		return 1;
	end
	return nil;
end

-- "Lead" while she is still in her car (Swamp: a player reaches the computer before
-- she arrives with the others) is lost, the trigger works once: the event at the end
-- of the drive makes her follow. She gets it again after that.
function Coop_EscortNote(e, ev)
	if (type(e) ~= "table" or not e.GetName or e:GetName() ~= "Valerie") then return; end
	local w = g_CoopEscort;
	w.leadAt = nil;
	if (ev == "Lead") then
		w.leadLater = nil;
		if (e.theVehicle) then
			w.leadLater = 1;
			Coop_Log("Valerie: asked to lead while in a vehicle, done when she is out and follows");
		end
	elseif (w.leadLater and type(_time) == "number") then
		w.leadLater = nil;
		w.leadAt = _time + 2;
	end
end

function Coop_LeadLate()
	local w = g_CoopEscort;
	if (not w.leadAt or type(_time) ~= "number" or _time < w.leadAt) then return; end
	w.leadAt = nil;
	local e = System:GetEntityByName("Valerie");
	if (type(e) ~= "table" or not e.cnt or (e.cnt.health or 0) <= 0 or type(e.Event_Lead) ~= "function") then return; end
	Coop_Log("Valerie: leads now, as asked while she was in the vehicle");
	e:Event_Lead(e);
end

-- Valerie leading the way (Swamp, Factory) stops at each point until a player
-- comes close; whether the game counts players 2-4 there is not known, so they
-- are counted here. Same call as the game's; she ignores it while walking.
function Coop_LeadTick()
	if (g_CoopOn ~= 1 or type(g_CoopSlots) ~= "table") then return; end
	local e = System:GetEntityByName("Valerie");
	if (type(e) ~= "table" or type(e.Behaviour) ~= "table" or e.Behaviour.Name ~= "SpecialLead" or e.LEADING
		or e.theVehicle or not e.cnt or (e.cnt.health or 0) <= 0 or type(e.Behaviour.OnCloseContact) ~= "function") then return; end
	local q = e:GetPos();
	local x = q.x; local y = q.y; local z = q.z;
	for id, slot in g_CoopSlots do
		local p = System:GetEntity(id);
		if (slot ~= 1 and type(p) == "table" and p.cnt and (p.cnt.health or 0) > 1) then
			q = p:GetPos();
			local dz = q.z - z;
			if ((q.x - x) * (q.x - x) + (q.y - y) * (q.y - y) < 16 and dz < 2 and dz > -2) then
				Coop_Log("Valerie leads on: P"..slot.." came close");
				e.Behaviour:OnCloseContact(e, p);
				return;
			end
		end
	end
end

-- Valerie after a fight. She goes back to leading or following only when an enemy
-- dies within 30 m, or one she knows of does; having killed them all farther away,
-- lost sight of the last one, or only heard a noise, she stays in cover for good
-- (Swamp, fence gate: 3 minutes with the team waiting at the gate). With nobody
-- fighting for 15 s (40 s while she still aims at a living enemy) and the team
-- near, she gets the game's own signal to carry on.
g_CoopEscort = { quiet = 0, at = -100, said = -100, pushed = -100 };

-- Following player 1 she can come to a stop on the way where she has no path to them
-- (b215 and b216, Swamp: P1 warped past the armoury). Standing still 25 to 80 m from
-- player 1 with no fight: asked to follow again after 10 s, put behind them after 25 s
-- (CCoopManager::UpdateLevelScripts).
--
-- Leading, she walks all the way to the next point without waiting for anybody: a
-- teammate standing in a narrow place on it stopped her for good (b218, Swamp, 744.5
-- 1035: 160 s). Standing still on the way with no fight: sent again after 8 s, put next
-- to the player closest to that point after 16 s (they got there, so she may).
function Coop_LeadStuck(e, w, dt)
	local q = e:GetPos();
	local x = q.x; local y = q.y; local z = q.z;
	if (w.again) then
		w.again = nil;
		Coop_LeadAgain(e);
	end
	local tp = Game:GetTagPoint(e:GetName().."_LEAD"..tostring(e.Properties.LEADING_COUNT));
	local still = w.lx and (x - w.lx) * (x - w.lx) + (y - w.ly) * (y - w.ly) < 0.25;
	w.lx = x; w.ly = y;
	if (not still or not e.LEADING or type(tp) ~= "table") then w.lost = 0; return; end
	local tx = tp.x; local ty = tp.y;
	local was = w.lost or 0;
	w.lost = was + dt;
	if (was < 8 and w.lost >= 8) then
		Coop_Log(format("Valerie: leads but stands still at %.1f %.1f: sent to point %s again", x, y, tostring(e.Properties.LEADING_COUNT)));
		Coop_LeadAgain(e);
	elseif (w.lost >= 16) then
		w.lost = 0;
		-- (still stuck next to one of them: another player the next time)
		if (w.triedAt ~= e.Properties.LEADING_COUNT) then w.triedAt = e.Properties.LEADING_COUNT; w.tried = {}; end
		local best = nil; local bd = 1e9;
		for id, slot in g_CoopSlots do
			local p = System:GetEntity(id);
			if (type(p) == "table" and not w.tried[slot] and p.GetPos and p.cnt and (p.cnt.health or 0) > 1 and not p.theVehicle and p.coop_riding ~= 1) then
				q = p:GetPos();
				local d = (q.x - tx) * (q.x - tx) + (q.y - ty) * (q.y - ty);
				local dh = (q.x - x) * (q.x - x) + (q.y - y) * (q.y - y);
				if (dh < 1600 and d < bd) then best = slot; bd = d; end
			end
		end
		if (best) then
			g_CoopEscortX = tx; g_CoopEscortY = ty;
			g_CoopEscortBring = best;
			w.tried[best] = 1;
			w.again = 1;
			Coop_Log("Valerie: something is in her way: put next to player "..best);
		else
			w.tried = {};
		end
	end
end

function Coop_LeadAgain(e)
	if (type(e.Behaviour) ~= "table" or e.Behaviour.Name ~= "SpecialLead" or type(e.Behaviour.OnCloseContact) ~= "function") then return; end
	e.LEADING = nil;
	e:SelectPipe(0, "standingthere");
	e.Behaviour:OnCloseContact(e, Coop_P1());
end

function Coop_EscortLost(e, w, dt, lead, beh)
	if (lead and beh == "SpecialLead") then Coop_LeadStuck(e, w, dt); return; end
	w.again = nil;
	local p = Coop_P1();
	if (lead or beh ~= "SpecialFollow" or type(p) ~= "table" or not p.cnt or (p.cnt.health or 0) <= 1
		or p.theVehicle or p.coop_riding == 1) then w.lost = 0; return; end
	local q = e:GetPos();
	local x = q.x; local y = q.y; local z = q.z;
	q = p:GetPos();
	local d = sqrt((q.x - x) * (q.x - x) + (q.y - y) * (q.y - y));
	local still = w.lx and (x - w.lx) * (x - w.lx) + (y - w.ly) * (y - w.ly) < 0.25;
	w.lx = x; w.ly = y;
	if (not still or d < 25 or d > 80) then w.lost = 0; return; end
	local was = w.lost or 0;
	w.lost = was + dt;
	if (was < 10 and w.lost >= 10) then
		Coop_Log(format("Valerie: follows player 1 but stands still, %.0f m away: asked again", d));
		AI:Signal(0, 1, "SPECIAL_FOLLOW", e.id);
	elseif (w.lost >= 25) then
		w.lost = 0;
		g_CoopEscortBring = 1;
		Coop_Log(format("Valerie: cannot get to player 1, %.0f m away: brought to them", d));
	end
end

-- The level calls her to a forklift only once ("GoPath"), and only people of its group within
-- its commrange hear it. Swamp: 100 m, and a team that is in the armoury early leaves her
-- further behind than that (b227: 112 m): never called, she fought on at the wrong side of the
-- building and nobody opened door 38. The call counts until she has heard it: she comes as
-- soon as she is within that range, after 45 s from anywhere.
function Coop_CallToForklift(v)
	local r = Coop_Forklift_GoPath(v);
	if (g_CoopOn == 1 and type(_time) == "number") then
		g_CoopCalled = { v = v, at = _time };
		Coop_Log("the level calls the people of "..tostring(v:GetName()).." to it");
	end
	return r;
end
function Coop_GroupOf(e)
	local g = nil;
	if (type(e.PropertiesInstance) == "table") then g = e.PropertiesInstance.groupid; end
	if (not g) then g = e.Properties.groupid; end
	return tostring(g);
end
function Coop_EscortCalled(e)
	local c = g_CoopCalled;
	if (not c) then return; end
	local v = c.v;
	if (type(v) ~= "table" or not v.GetPos or v.bExploded == 1 or type(v.driverT) ~= "table" or v.driverT.entity or e.theVehicle
		or type(v.Properties) ~= "table" or Coop_GroupOf(v) ~= Coop_GroupOf(e) or _time < c.at) then g_CoopCalled = nil; return; end
	if (_time - c.at < 4) then return; end
	local q = e:GetPos();
	local x = q.x; local y = q.y;
	q = v:GetPos();
	local d = sqrt((q.x - x) * (q.x - x) + (q.y - y) * (q.y - y));
	if (d > (v.Properties.commrange or 100) * 0.95 and _time - c.at < 45) then
		if (not c.said) then
			c.said = 1;
			Coop_Log(format("Valerie: did not hear the call to %s, %.0f m away: comes when she is closer", tostring(v:GetName()), d));
		end
		return;
	end
	local b = nil; if (type(AIBehaviour) == "table") then b = AIBehaviour.DEFAULT; end
	g_CoopCalled = nil;
	if (type(b) ~= "table" or type(b.SHARED_ENTER_ME_VEHICLE) ~= "function") then return; end
	Coop_Log(format("Valerie: called to %s again, %.0f m from it, was in %s", tostring(v:GetName()), d, tostring(e.Behaviour.Name)));
	b:SHARED_ENTER_ME_VEHICLE(e, v);
end

-- Called to a vehicle (Swamp: the forklift, as soon as player 1 is in the armoury) she
-- walks to it from wherever she is. Still fighting far behind, she ran up to a side of
-- the building with no way in and stood there for good (b223, 629.5 1066.5). Standing
-- still for 12 s, not at the vehicle: put next to the player closest to it, and sent to
-- it again. After two tries she gets in from there, as the game does itself when it finds no way.
function Coop_EscortBoard(e, w)
	local v = e.theVehicle;
	local t = nil;
	if (type(v) == "table" and type(VC) == "table" and VC.FindUserTable and v.GetPos and v.passengerLimit) then t = VC.FindUserTable(v, e); end
	if (type(t) ~= "table" or t.state ~= 0) then w.board = nil; return; end
	local b = w.board;
	if (not b or b.v ~= v or _time < b.at or _time - b.at > 3) then b = { v = v, at = _time, still = 0, n = 0 }; w.board = b; end
	local dt = _time - b.at;
	b.at = _time;
	local q = e:GetPos();
	local x = q.x; local y = q.y; local z = q.z;
	if (b.again) then
		b.again = nil; b.x = nil; b.still = 0;
		Coop_InsideTriggers(e);
		local spot = nil;
		if (t.anchor) then spot = AI:FindObjectOfType(v.id, 25, t.anchor); end
		e:SelectPipe(0, "standingthere");
		if (spot) then e:SelectPipe(0, "b_user_getin", spot); else v:DoEnter(e); end
		return;
	end
	local still = b.x and (x - b.x) * (x - b.x) + (y - b.y) * (y - b.y) < 0.25;
	b.x = x; b.y = y;
	if (still) then b.still = b.still + dt; else b.still = 0; end
	if (b.still < 12) then return; end
	q = v:GetPos();
	local vx = q.x; local vy = q.y;
	local d = sqrt((vx - x) * (vx - x) + (vy - y) * (vy - y));
	local best = nil; local bd = 625;
	for id, slot in g_CoopSlots do
		local p = System:GetEntity(id);
		if (type(p) == "table" and p.GetPos and p.cnt and (p.cnt.health or 0) > 1 and not p.theVehicle and p.coop_riding ~= 1) then
			q = p:GetPos();
			local dp = (q.x - vx) * (q.x - vx) + (q.y - vy) * (q.y - vy);
			if (dp < bd) then bd = dp; best = slot; end
		end
	end
	if (not best) then return; end     -- (nobody at the vehicle yet)
	b.still = 0;
	b.n = b.n + 1;
	if (b.n > 2) then
		Coop_Log(format("Valerie: still not at %s: gets in from %.0f m away", tostring(v:GetName()), d));
		b.n = 0;
		v:DoEnter(e);
		return;
	end
	Coop_Log(format("Valerie: no way to %s, stands still at %.1f %.1f, %.0f m from it: put next to player %d", tostring(v:GetName()), x, y, d, best));
	g_CoopEscortX = vx; g_CoopEscortY = vy;
	g_CoopEscortBring = best;
	b.again = 1;
end

-- Put into a trigger's box nobody has "entered" it: the level's triggers for her alone
-- (Swamp: she opens the armoury's door 38) are set off here as if she had walked in.
function Coop_InsideTriggers(e)
	local q = e:GetPos();
	local x = q.x; local y = q.y; local z = q.z + 0.5;
	local list = System:GetEntities();
	if (type(list) ~= "table") then return; end
	for i, o in list do
		if (type(o) == "table" and type(o.IsValidSource) == "function" and type(o.Properties) == "table" and type(o.Properties.DimX) == "number"
			and o.Properties.bOnlySpecialAI == 1 and o.GetState and o:GetState() == "Empty") then
			q = o:GetPos();
			if (abs(q.x - x) < o.Properties.DimX / 2 and abs(q.y - y) < o.Properties.DimY / 2 and abs(q.z - z) < o.Properties.DimZ / 2 + 0.5
				and o:IsValidSource(e) ~= 0) then
				Coop_Log("Valerie: was put inside "..tostring(o:GetName())..", counts as entered");
				o.Who = e;
				o:GotoState("Occupied");
			end
		end
	end
end

function Coop_EscortFights(b)
	return strfind(b, "^Cover") or strfind(b, "^Job_") or b == "DigIn" or b == "LeanFire" or b == "UnderFire"
		or b == "HoldPosition" or b == "RunToFriend" or b == "RunToAlarm";
end

function Coop_EscortTick()
	if (g_CoopOn ~= 1 or type(g_CoopSlots) ~= "table" or type(_time) ~= "number") then return; end
	local w = g_CoopEscort;
	local e = System:GetEntityByName("Valerie");
	if (type(e) ~= "table" or type(e.Behaviour) ~= "table" or type(e.Properties) ~= "table" or not e.cnt
		or (e.cnt.health or 0) <= 0) then w.quiet = 0; return; end
	Coop_EscortCalled(e);
	if (e.theVehicle) then w.quiet = 0; Coop_EscortBoard(e, w); return; end
	w.board = nil;
	local dt = _time - w.at;
	if (dt < 0 or dt > 3) then dt = 0; w.said = -100; w.pushed = -100; end
	w.at = _time;
	local sb = e.AI_SpecialBehaviour;
	local lead = nil;
	if (sb == "SPECIAL_LEAD") then lead = 1; elseif (sb ~= "SPECIAL_FOLLOW") then w.quiet = 0; w.blind = nil; return; end
	local beh = tostring(e.Behaviour.Name);
	local hp = e.cnt.health;
	local hurt = w.hp and hp < w.hp;
	w.hp = hp;
	Coop_EscortLost(e, w, dt, lead, beh);
	local fights = Coop_EscortFights(beh);
	if (not fights and not w.blind) then w.quiet = 0; return; end

	-- where everybody is
	local q = e:GetPos();
	local x = q.x; local y = q.y; local z = q.z;
	local tp = nil;
	if (lead) then tp = Game:GetTagPoint("Valerie_LEAD"..tostring(e.Properties.LEADING_COUNT)); end
	local tx = nil; local ty = nil;
	if (type(tp) == "table" and tp.x) then tx = tp.x; ty = tp.y; end
	local near = nil;
	if (not lead) then near = 1; end     -- (following she goes to player 1, wherever they are)
	for id, slot in g_CoopSlots do
		local p = System:GetEntity(id);
		if (type(p) == "table" and p.GetPos and p.cnt and (p.cnt.health or 0) > 1) then
			q = p:GetPos();
			if ((q.x - x) * (q.x - x) + (q.y - y) * (q.y - y) < 625) then near = 1; end
			if (tx and (q.x - tx) * (q.x - tx) + (q.y - ty) * (q.y - ty) < 225) then near = 1; end
		end
	end

	-- who still fights: a living enemy near her or near a player, aiming at one of us
	local foe = nil;
	local list = System:GetEntities();
	if (type(list) == "table") then
		for i, o in list do
			if (not foe and type(o) == "table" and o ~= e and type(o.Behaviour) == "table" and type(o.Properties) == "table" and o.id
				and o.Properties.species and o.Properties.species ~= e.Properties.species and type(o.cnt) ~= "nil"
				and o.GetPos and (o.cnt.health or 0) > 0) then
				local t = AI:GetAttentionTargetOf(o.id);
				if (type(t) == "table" and t.id and (t == e or g_CoopSlots[t.id])) then
					q = o:GetPos();
					local d = sqrt((q.x - x) * (q.x - x) + (q.y - y) * (q.y - y));
					local ox = q.x; local oy = q.y;
					q = t:GetPos();
					local d2 = sqrt((q.x - ox) * (q.x - ox) + (q.y - oy) * (q.y - oy));
					-- (a teammate's fight far from her is not hers)
					local d3 = sqrt((q.x - x) * (q.x - x) + (q.y - y) * (q.y - y));
					if (d < 40 or (d2 < 25 and d3 < 40)) then foe = tostring(o:GetName())..format(" (%.0f m from her) aims at ", d)..tostring(t:GetName()); end
				end
			end
		end
	end

	-- on her way again after a second push: she does not look for enemies until she
	-- is there, at most 12 s, and never with a fight on
	if (w.blind) then
		if (foe or hurt or _time > w.blind or (lead and not e.LEADING and _time > w.pushed + 3)) then
			AI:MakePuppetIgnorant(e.id, 0);
			w.blind = nil;
		end
		if (not fights) then w.quiet = 0; return; end
	end

	local need = 15;
	local t = AI:GetAttentionTargetOf(e.id);
	local ts = "none";
	if (type(t) == "table" and t.GetName) then
		ts = tostring(t:GetName());
		if (t.GetPos) then q = t:GetPos(); ts = ts..format(" (%.0f m)", sqrt((q.x - x) * (q.x - x) + (q.y - y) * (q.y - y))); end
		if (type(t.cnt) ~= "nil" and (t.cnt.health or 0) > 0) then need = 40; else ts = ts.." dead"; end
	elseif (t) then ts = "a place she remembers or a sound"; end
	if (foe or hurt) then w.quiet = 0; else w.quiet = w.quiet + dt; end
	if (_time > w.said + 10) then
		w.said = _time;
		local why = format("quiet for %.0f of %d s", w.quiet, need);
		if (foe) then why = "a fight: "..foe; elseif (hurt) then why = "she was hit"; elseif (not near) then why = why..", no player near her or the next point"; end
		Coop_Log("Valerie stays in "..beh.." ("..sb.."), target "..ts..", "..why);
	end
	if (w.quiet < need or not near) then return; end
	w.quiet = 0;
	Coop_Log("Valerie: nobody fights any more, she carries on ("..sb.." from "..beh..", target "..ts..")");
	e:TriggerEvent(AIEVENT_CLEAR);
	e:TriggerEvent(AIEVENT_CLEARSOUNDEVENTS);
	AI:Signal(0, 1, sb, e.id);
	-- back in cover soon after the last time: something she sees keeps her there
	if (_time - w.pushed < 90) then w.blindNext = 1; end
	w.pushed = _time;
end

-- The signal's own handler makes her look for enemies again, so this comes after it.
function Coop_EscortBlind()
	local w = g_CoopEscort;
	if (g_CoopOn ~= 1 or not w.blindNext or type(_time) ~= "number" or _time < w.pushed + 0.5) then return; end
	w.blindNext = nil;
	local e = System:GetEntityByName("Valerie");
	if (type(e) ~= "table" or not e.cnt or (e.cnt.health or 0) <= 0) then return; end
	AI:MakePuppetIgnorant(e.id, 1);
	w.blind = _time + 12;
	Coop_Log("Valerie: ignores enemies who are not fighting for up to 12 s, to get to the next point");
end

-- Tester's god mode only: a player within 3 m of a trigger's marker who has not
-- entered it is written to the tracker once, with the reason (switched off, or
-- where its area really is).
g_CoopProbed = {};
function Coop_ProbeTick()
	if (g_CoopOn ~= 1 or g_CoopGod ~= 1 or not Game.CoopAreaOf or type(g_CoopSlots) ~= "table") then return; end
	local list = System:GetEntities();
	if (type(list) ~= "table") then return; end
	local ps = {};
	for id, slot in g_CoopSlots do
		local p = System:GetEntity(id);
		if (type(p) == "table" and p.GetPos and p.cnt and (p.cnt.health or 0) > 1) then
			local q = p:GetPos();
			ps[slot] = { id = id, x = q.x, y = q.y, z = q.z };
		end
	end
	for i, e in list do
		if (type(e) == "table" and type(e.Event_Enter) == "function" and type(e.Properties) == "table" and e.GetPos and e.GetName and e.type == "Trigger") then
			local q = e:GetPos();
			for slot, p in ps do
				local dx = p.x - q.x; local dy = p.y - q.y; local dz = p.z - q.z;
				local inside = type(e.CoopIn) == "table" and e.CoopIn[p.id];
				if (dx * dx + dy * dy < 9 and dz < 3 and dz > -4) then
					local off = Coop_TriggerOff(e);
					local nm = tostring(e:GetName());
					local why = nil;
					local key = nm.." "..slot;
					if (off) then
						why = "switched off, or already used";
						key = key.." off";
					elseif (not inside) then
						local a = Game:CoopAreaOf(nm);
						if (a) then why = "not in its area, which is "..a;
						elseif (type(e.Properties.DimX) == "number") then
							why = format("not in its box, %.1f x %.1f x %.1f m around it", e.Properties.DimX, e.Properties.DimY, e.Properties.DimZ);
						end
					end
					if (why and g_CoopProbed[key] ~= 1) then
						g_CoopProbed[key] = 1;
						Coop_Log("near trigger "..nm..format(" (%.1f %.1f %.1f)", q.x, q.y, q.z)..": P"..slot..format(" at %.1f %.1f %.1f, ", p.x, p.y, p.z)..why);
					end
				end
			end
		end
	end
end
function Coop_WatchTick()
	if (g_CoopOn ~= 1 or not Game.CoopTrack) then return; end
	local now = _time; if (type(now) ~= "number") then return; end
	for name, w in g_CoopWatch do
		if (now >= w.at or w.at - now > 10) then
			w.at = now + 3;
			local e = System:GetEntityByName(name);
			if (type(e) == "table" and e.GetPos and e.cnt and type(e.cnt.health) == "number") then
				local q = e:GetPos();
				local x = q.x; local y = q.y; local z = q.z;
				local beh = "?";
				if (type(e.Behaviour) == "table" and e.Behaviour.Name) then beh = tostring(e.Behaviour.Name); end
				local s = "health "..format("%.0f", e.cnt.health)..", behaviour "..beh;
				if (type(e.Properties) == "table") then
					local n = e.Properties.LEADING_COUNT;
					if (type(n) == "number" and n >= 0) then
						s = s..", lead point "..n;
						local tp = Game:GetTagPoint(name.."_LEAD"..n);
						if (type(tp) == "table" and tp.x) then
							s = s..format(" at %.1f %.1f %.1f", tp.x, tp.y, tp.z);
							if (e.LEADING) then s = s.." (walking there)"; else s = s.." (waits for a player to come close)"; end
						end
					end
					if (e.Properties.bInvulnerable == 1) then s = s..", invulnerable"; end
				end
				if (e.theVehicle and e.theVehicle.GetName) then s = s..", in "..tostring(e.theVehicle:GetName()); end
				local moved = 99;
				if (w.x) then moved = sqrt((x - w.x) * (x - w.x) + (y - w.y) * (y - w.y) + (z - w.z) * (z - w.z)); end
				if (moved > 1 or s ~= w.s or now >= w.said + 30 or now < w.said) then
					local near = nil; local who = 0;
					if (type(g_CoopSlots) == "table") then
						for id, slot in g_CoopSlots do
							local p = System:GetEntity(id);
							if (type(p) == "table" and p.GetPos) then
								q = p:GetPos();
								local d = sqrt((q.x - x) * (q.x - x) + (q.y - y) * (q.y - y) + (q.z - z) * (q.z - z));
								if (not near or d < near) then near = d; who = slot; end
							end
						end
					end
					local ns = ""; if (near) then ns = format(", closest P%d %.0f m", who, near); end
					Game:CoopTrack("watch "..name..": "..format("%.1f %.1f %.1f", x, y, z)..", "..s..ns);
					w.x = x; w.y = y; w.z = z; w.s = s; w.said = now;
				end
			end
		end
	end
end

-- A trigger the level has not turned on yet (or has used up) ignores Enter.
function Coop_TriggerOff(e)
	if (type(e) ~= "table" or type(e.Event_Enter) ~= "function") then return nil; end
	if (e.Enabled ~= nil and e.Enabled ~= 1) then return 1; end
	if (e.GetState and e:GetState() == "Inactive") then return 1; end
	return nil;
end

-- Trigger entered: by whom (tracker), at most once per trigger per 5 s.
Coop_TrigLogAt = {};
function Coop_LogTrigger(self, sender)
	if (not Game.CoopTrack or not self.GetName) then return; end
	local nm = tostring(self:GetName());
	local now = _time; if (type(now) ~= "number") then now = 0; end
	if (type(sender) == "table" and sender.id and g_CoopSlots and g_CoopSlots[sender.id] and not Coop_TriggerOff(self)) then
		g_CoopTrigBy[g_CoopSlots[sender.id]] = { nm = nm, at = now };
	end
	if (Coop_TrigLogAt[nm] and now < Coop_TrigLogAt[nm]) then return; end
	Coop_TrigLogAt[nm] = now + 5;
	local who = "?";
	if (type(sender) == "table" and sender.id and g_CoopSlots and g_CoopSlots[sender.id]) then who = "P"..g_CoopSlots[sender.id];
	elseif (type(sender) == "table" and sender.GetName) then who = tostring(sender:GetName()); end
	local off = "";
	if (Coop_TriggerOff(self)) then off = ", but it is switched off (the level turns it on later): nothing happens"; end
	Game:CoopTrack("trigger "..nm.." entered by "..who..off);
end
-- Half a second after USE found nothing by itself: levers, buttons and card slots
-- are triggers of the level, they look at the button on their own.
g_CoopTrigBy = {};
function Coop_UseAnswer(slot)
	local t = g_CoopTrigBy[slot];
	local now = _time; if (type(now) ~= "number") then now = 0; end
	if (t and now >= t.at and now - t.at < 1) then
		Game:CoopTrack("P"..slot.." use pressed: the level's trigger "..t.nm.." answered");
	else
		Game:CoopTrack("P"..slot.." use pressed: nothing here to use");
	end
end
-- Doors and lifts: what the level's events (levers, scenes) do to them.
Coop_DoorLogAt = {};
function Coop_MakeDoorLog(f, what)
	return function(self, sender)
		if (g_CoopOn == 1 and Game.CoopTrack and self.GetName) then
			local nm = tostring(self:GetName()).." "..%what;
			local now = _time; if (type(now) ~= "number") then now = 0; end
			if (not Coop_DoorLogAt[nm] or now >= Coop_DoorLogAt[nm] or now + 20 < Coop_DoorLogAt[nm]) then
				Coop_DoorLogAt[nm] = now + 10;
				local st = ""; if (self.GetState) then st = " (was "..tostring(self:GetState())..")"; end
				local by = ""; if (type(sender) == "table" and sender ~= self and sender.GetName) then by = ", by "..tostring(sender:GetName()); end
				Game:CoopTrack("door/lift "..nm..st..by);
			end
		end
		return %f(self, sender);
	end
end
function Coop_MakeUnlockLog(f)
	return function(self, sender)
		local who = "?";
		if (type(self.Who) == "table" and self.Who.id and g_CoopSlots and g_CoopSlots[self.Who.id]) then who = "P"..g_CoopSlots[self.Who.id]; end
		if (Game.CoopTrack and self.GetName) then Game:CoopTrack("trigger "..tostring(self:GetName()).." unlocked by "..who); end
		return %f(self, sender);
	end
end

-- A driver got in while the trigger their boat fires was still switched off (Carrier:
-- the boat cut loose before the talk that comes first): remembered, and fired when
-- the level switches the trigger on and a player still drives that vehicle.
g_CoopEarlyDriver = {};
function Coop_EarlyDriver(self, sender)
	if (g_CoopOn ~= 1 or type(sender) ~= "table" or type(sender.driverT) ~= "table" or not self.id) then return; end
	if (Coop_TriggerOff(self) and self.bTriggered ~= 1 and Coop_Slot(sender.driverT.entity)) then g_CoopEarlyDriver[self.id] = sender; end
end
function Coop_EarlyDriverFire(self)
	local v = nil; if (self.id) then v = g_CoopEarlyDriver[self.id]; end
	if (not v) then return; end
	g_CoopEarlyDriver[self.id] = nil;
	if (System:GetEntity(v.id) ~= v or type(v.driverT) ~= "table" or not Coop_Slot(v.driverT.entity) or Coop_TriggerOff(self)) then return; end
	Coop_Log("trigger "..tostring(self:GetName()).." now works: P"..Coop_Slot(v.driverT.entity).." already drives "..tostring(v:GetName()));
	self:Event_Enter(v);
end

function Coop_MakeTrigLog(f)
	return function(self, sender)
		Coop_LogTrigger(self, sender);
		Coop_EarlyDriver(self, sender);
		if (g_CoopOn == 1) then return Coop_AsP1(%f, {self, sender; n = 2}); end
		return %f(self, sender);
	end
end

-- The game puts anybody in a boat out as soon as their body touches something
-- solid (looked at every 0.3 s). A boat lying against a hull or a pier is touching
-- from the start: they were out again at once (Carrier's Zodiac0 below the ship,
-- b197). Whoever touches something when they get in stays in until the boat was
-- clear of it once; after that, only a touch of more than a second counts.
g_CoopTouch = {};

-- A level or save loads (ForgetBodies): ids and times of the level before mean
-- nothing now. An id is used again for something else, and _time starts again.
-- Tester (coop_event=gesture): the nearest living soldier calls for reinforcements with their
-- arms, by the same signal as AI/Behaviors/DEFAULT.lua (the only gesture of the pack that always
-- plays: the others are for team leaders, or one time in ten when they lose sight of somebody).
function Coop_TestGesture(direct)
	if (not _localplayer) then return; end
	local v = _localplayer:GetPos();
	local x, y = v.x, v.y;
	local best, dist;
	local i, e;
	for i, e in System:GetEntities() do
		if (type(e) == "table" and (not Coop_Slot(e)) and e.Behaviour and e.cnt and (e.cnt.health or 0) > 0 and type(e.Properties) == "table" and e.Properties.AnimPack) then
			local p = e:GetPos();
			local d = (p.x - x) * (p.x - x) + (p.y - y) * (p.y - y);
			if (not dist or d < dist) then best = e; dist = d; end
		end
	end
	if (not best) then Coop_Log("gesture: nobody living with a gesture pack here"); return; end
	Coop_Log("gesture: asked of "..best:GetName()..", "..floor(sqrt(dist)).." m from player 1");
	if (direct) then g_CoopGestureId = best.id; return; end
	AI:Signal(SIGNALID_READIBILITY, 1, "CALL_REINFORCEMENTS", best.id);
end

-- What takes up the scripts' memory, for the tester (coop_event=memory): entries reached from
-- each global, each table counted once, where it is met first.
function Coop_Census()
	local before = gcinfo();
	if (collectgarbage) then collectgarbage(); end
	Game:CoopTrack("memory: scripts "..before.." KB, "..gcinfo().." KB after clearing up");
	local seen, count, G = {}, {}, globals();
	local tables, entries, funcs = 0, 0, 0;
	seen[G] = 1; seen[seen] = 1; seen[count] = 1;
	for name, v in G do
		if (type(v) == "table" and not seen[v]) then
			local list, i, last, n = { v }, 1, 1, 0;
			seen[v] = 1; seen[list] = 1;
			while (i <= last) do
				local t = list[i];
				list[i] = nil;
				i = i + 1;
				tables = tables + 1;
				for k, x in t do
					n = n + 1;
					if (type(x) == "function" and not seen[x]) then seen[x] = 1; funcs = funcs + 1; end
					if (type(x) == "table" and not seen[x]) then seen[x] = 1; last = last + 1; list[last] = x; end
					if (type(k) == "table" and not seen[k]) then seen[k] = 1; last = last + 1; list[last] = k; end
				end
			end
			count[name] = n;
			entries = entries + n;
		end
	end
	-- (the same here and more KB = held by the game's own code or inside our functions, not by a table)
	Game:CoopTrack("memory: reached from the scripts: "..tables.." tables, "..entries.." entries, "..funcs.." functions");
	local text = "";
	for r = 1, 24 do
		local best, most = nil, 0;
		for name, n in count do if (n > most) then best = name; most = n; end end
		if (not best) then break; end
		count[best] = nil;
		text = text.." "..tostring(best).."="..most;
		if (mod(r, 8) == 0) then Game:CoopTrack("memory: script entries:"..text); text = ""; end
	end
	if (text ~= "") then Game:CoopTrack("memory: script entries:"..text); end
	Coop_WrapReport("now");
end

function Coop_ResetLevel()
	-- Only this level's and the last one's: these tables kept every level's functions for good.
	g_CoopDepthOld = g_CoopDepth; g_CoopDepth = {};
	g_CoopMissionOld = g_CoopMissionWrapped; g_CoopMissionWrapped = {};
	if (g_NWMis) then g_NWMisOld = g_NWMis; g_NWMis = {}; end
	g_CoopHeliHit = {};
	g_CoopLadJump = {};
	g_CoopLadIgn = {};
	g_CoopLadIn = {};
	g_CoopSavedSeat = {};
	g_CoopTrigBy = {};
	Coop_DoorLogAt = {};
	Coop_TrigLogAt = {};
	g_CoopSwaps = {};
	g_CoopNoPick = {};
	g_CoopOwnDrop = {};
	g_CoopTestGun = nil;
	g_CoopTestHud = nil;
	g_CoopWpnPickups = {};
	g_CoopWpnPickupsAt = -100;
	g_CoopCharges = {};
	g_CoopFpOut = {};
	g_CoopDmgPending = {};
	g_CoopOutside = {};
	g_CoopProbed = {};
	g_CoopEarlyDriver = {};
	g_CoopSh = nil;
	g_CoopTouch = {};
	g_CoopEscort = { quiet = 0, at = -100, said = -100, pushed = -100 };
	g_CoopCalled = nil;
	g_CoopChains = {};
	g_CoopChainsAt = -100;
	g_CoopChainSaidAt = -100;
	g_CoopTrigGrace = nil;
	Coop_TrigLogAt = {};
	for name, w in g_CoopWatch do
		w.at = -100;
		w.said = -100;
	end
end
function Coop_UpdateCollisions(self)
	local s = Coop_Slot(self);
	local v = self.theVehicle;
	if (not s or type(v) ~= "table" or not v.IsBoat or not VC) then
		if (s) then g_CoopTouch[self.id] = nil; end
		return Coop_UpdColl_Orig(self);
	end
	local w = g_CoopTouch[self.id];
	if (not w or w.v ~= v) then w = { v = v, n = 0 }; g_CoopTouch[self.id] = w; end
	local c = self:CheckCollisions(1);
	local first = nil;
	if (type(c) == "table" and type(c.contacts) == "table") then first = c.contacts[1]; end
	if (not first) then
		w.clear = 1; w.n = 0;
		return;
	end
	w.n = w.n + 1;
	local what = "part of the level";
	if (type(first.collider) == "table" and first.collider.GetName) then what = tostring(first.collider:GetName()); end
	if (type(first.center) == "table") then what = what..format(" at %.1f %.1f %.1f", first.center.x, first.center.y, first.center.z); end
	if (w.clear and w.n >= 4) then
		local t = VC.FindUserTable(v, self);
		if (t) then
			VC.CanGetOut(v, t);   -- (finds the way out)
			g_CoopOutWhy = "touches "..what;
			VC.ReleaseUser(v, t);
			g_CoopOutWhy = nil;
		end
	elseif (not w.said) then
		w.said = 1;
		Coop_Log("seat: P"..s.." in "..tostring(v:GetName()).." touches "..what..": stays in");
	end
end
function Coop_PatchBoatTouch()
	if (type(BasicPlayer) == "table" and type(BasicPlayer.UpdateCollisions) == "function" and BasicPlayer.UpdateCollisions ~= Coop_UpdateCollisions) then
		Coop_UpdColl_Orig = BasicPlayer.UpdateCollisions;
		BasicPlayer.UpdateCollisions = Coop_UpdateCollisions;
	end
end

-- Hanging chains that hold something (Carrier's boat) are a few centimetres
-- wide and hard to hit with a stick; with real shots nobody cut them (b200). So
-- a co-op player's shot counts when it passes within 0.6 m of a chain that holds
-- something (0.3 m for others). Something solid up to 2.5 m before the chain
-- (a railing, the edge of a deck) does not matter for a chain that holds something.
-- (Called by CWeaponClass::Fire after the game's own hits; a chain that was
-- really hit is cut by then.) Explosions near a chain cut it as well.
g_CoopChains = {};
g_CoopChainsAt = -100;
g_CoopChainSaidAt = -100;
function Coop_FindChains()
	if (_time <= g_CoopChainsAt + 20 and _time >= g_CoopChainsAt) then return; end
	g_CoopChainsAt = _time;
	g_CoopChains = {};
	local n = 0;
	local list = System:GetEntities();
	if (type(list) ~= "table") then return; end
	for i, v in list do
		if (type(v) == "table" and type(v.Event_ChainBroken) == "function" and v.GetPos) then g_CoopChains[v.id] = 1; n = n + 1; end
	end
	if (n ~= g_CoopChainCount) then
		g_CoopChainCount = n;
		Coop_Log("chains: "..n.." that can be shot in this level");
	end
end
-- the chain, its top, its length and whether it holds something; nil once cut
function Coop_ChainOf(cid)
	local e = System:GetEntity(cid);
	if (type(e) ~= "table" or type(e.Event_ChainBroken) ~= "function" or e.bWasDetached == 1 or type(e.OnDamage) ~= "function") then return nil; end
	local q = e:GetPos();
	local x = q.x; local y = q.y; local z = q.z;
	local len = 2.5;
	local holds = nil;
	if (type(e.Properties) == "table" and type(e.Properties.AttachTo) == "string" and e.Properties.AttachTo ~= "") then
		holds = 1;
		local a = System:GetEntityByName(e.Properties.AttachTo);
		if (type(a) == "table" and a.GetPos) then
			local l = z - a:GetPos().z;
			if (l > 0.5 and l < 12) then len = l; end
		end
	end
	return e, x, y, z, len, holds;
end
function Coop_CutChain(e, by, px, py, pz, dx, dy, dz)
	Coop_CallAs(by, e.OnDamage, { e, { dir = { x = dx, y = dy, z = dz }, pos = { x = px, y = py, z = pz },
		damage = 50, target = e, shooter = by, landed = 1, impact_force_mul_final = 5, impact_force_mul = 5, damage_type = "normal" }; n = 2 });
end
function Coop_ShotNearChain(id, ox, oy, oz, dx, dy, dz, dist)
	if (type(_time) ~= "number") then return; end
	Coop_FindChains();
	local best = nil; local bt = 1000;
	local close = nil; local cd = 2.5; local ct = 0;
	for cid, one in g_CoopChains do
		local e, cx, cy, cz, len, holds = Coop_ChainOf(cid);
		if (e) then
			local reach = 0.3; local past = 0.3;
			if (holds) then reach = 0.6; past = 2.5; end
			local x = cx - ox; local y = cy - oy;
			local k = 0;
			while (k <= len) do
				local z = cz - oz - k;
				local t = x * dx + y * dy + z * dz;
				if (t > 0 and t < 80) then
					local px = x - t * dx; local py = y - t * dy; local pz = z - t * dz;
					local d = sqrt(px * px + py * py + pz * pz);
					if (d < reach and t < dist + past and t < bt) then best = e; bt = t; end
					if (d < cd) then close = e; cd = d; ct = t; end
				end
				k = k + 0.1;
			end
		end
	end
	if (not close and not best) then return; end
	local by = System:GetEntity(id);
	if (type(by) ~= "table") then return; end
	if (best or _time > g_CoopChainSaidAt + 0.4 or _time < g_CoopChainSaidAt) then
		g_CoopChainSaidAt = _time;
		local r = "too far off";
		if (best) then r = "counts as a hit"; elseif (cd < 0.6) then r = "something solid is in the way"; end
		Coop_Log("shot of P"..tostring(Coop_Slot(by))..format(" passes %.2f m from ", cd)..tostring((close or best):GetName())
			..format(", %.1f m away, first solid thing at %.1f m: ", ct, dist)..r);
	end
	if (best) then Coop_CutChain(best, by, ox + bt * dx, oy + bt * dy, oz + bt * dz, dx, dy, dz); end
end
function Coop_BlastNearChain(id, x, y, z, radius)
	if (type(_time) ~= "number" or type(g_CoopSlots) ~= "table") then return; end
	Coop_FindChains();
	if (radius > 5) then radius = 5; end
	local by = System:GetEntity(id);
	if (type(by) ~= "table") then return; end
	for cid, one in g_CoopChains do
		local e, cx, cy, cz, len = Coop_ChainOf(cid);
		if (e) then
			local pz = z;
			if (pz > cz) then pz = cz; elseif (pz < cz - len) then pz = cz - len; end
			local dx = cx - x; local dy = cy - y; local dz = pz - z;
			local d = sqrt(dx * dx + dy * dy + dz * dz);
			if (d < radius) then
				Coop_Log("explosion of P"..tostring(Coop_Slot(by))..format(" %.1f m from ", d)..tostring(e:GetName())..": cut");
				if (d < 0.01) then dx = 1; d = 1; end
				Coop_CutChain(e, by, cx, cy, pz, dx / d, dy / d, dz / d);
			end
		end
	end
end

-- Get a player out of the vehicle seat the game gave them (tester warps).
function Coop_LeaveVehicle(id)
	local p = System:GetEntity(id);
	if (type(p) ~= "table" or type(p.theVehicle) ~= "table" or not VC or not VC.ReleaseUserOnShutdown) then return 0; end
	Coop_CallAs(p, VC.ReleaseUserOnShutdown, { p.theVehicle, p; n = 2 });
	return 1;
end

-- Jumped off a ladder (run 538: player 1 came off, fell 1.6 m, slid off the teammate behind
-- them back against the ladder and hung on it again, all within two seconds; run 540: the same
-- with 0.8 s of refusing, they touched it just after that): no ladder takes them until they
-- walk forward again, 1 s after the jump at the earliest (Coop_LadderAgain, from
-- CCoopManager::LadderMove), or for 5 s.
g_CoopLadJump = {};
g_CoopLadIgn = {};
g_CoopLadIn = {};
function Coop_MakeLadderEnter(f)
	g_CoopLadEnter = f;
	return Coop_Wrapped(f, function(self, p)
		if (type(p) == "table" and p.id) then g_CoopLadIn[p.id] = self; end
		if (type(p) == "table" and p.id and g_CoopLadJump[p.id] and type(_time) == "number") then
			local d = _time - g_CoopLadJump[p.id];
			if (d >= 0 and d < 5) then
				if (g_CoopLadIgn[p.id] ~= self) then Coop_Log(tostring(p:GetName()).." jumped off a ladder "..format("%.2f", d).." s ago: "..tostring(self:GetName()).." does not take them"); end
				g_CoopLadIgn[p.id] = self;
				return;
			end
		end
		return %f(self, p);
	end);
end
function Coop_MakeLadderLeave(f)
	return Coop_Wrapped(f, function(self, p)
		if (type(p) == "table" and p.id and g_CoopLadIgn[p.id] == self) then g_CoopLadIgn[p.id] = nil; end
		if (type(p) == "table" and p.id and g_CoopLadIn[p.id] == self) then g_CoopLadIn[p.id] = nil; end
		return %f(self, p);
	end);
end
-- A joined PC: another PC's player is on (1) or off (0) a ladder on the host (CCoopManager::NetLadderSays).
function Coop_NetLadder(id, on)
	local p = System:GetEntity(id);
	if (type(p) ~= "table") then return; end
	local l = g_CoopLadIn[id];
	if (on == 1) then
		if (l and not p.ladder and g_CoopLadEnter) then g_CoopLadEnter(l, p); end
	else
		if (p.ladder) then Coop_LeaveLadder(id); end
		if (p.cnt) then p.cnt:UseLadder(0); end
		g_CoopLadIn[id] = l;      -- (still in its box)
	end
end
function Coop_LadderJump(id)
	g_CoopLadJump[id] = _time;
end
function Coop_LadderAgain(id)
	local l = g_CoopLadIgn[id];
	g_CoopLadIgn[id] = nil;
	g_CoopLadJump[id] = nil;
	local p = System:GetEntity(id);
	if (not l or type(p) ~= "table" or p.ladder or not g_CoopLadEnter) then return; end
	Coop_Log(tostring(p:GetName()).." walks on: "..tostring(l:GetName()).." takes them again");
	Coop_CallAs(p, g_CoopLadEnter, { l, p; n = 2 });
end

-- Off a ladder, as the ladder itself does it when somebody leaves its box.
function Coop_LeaveLadder(id)
	local p = System:GetEntity(id);
	if (type(p) ~= "table") then return 0; end
	local l = p.ladder;
	if (type(l) ~= "table" or type(l.OnLeaveArea) ~= "function") then p.ladder = nil; return 0; end
	Coop_CallAs(p, l.OnLeaveArea, { l, p; n = 2 });
	return 1;
end

-- Off a mounted gun: down, or moved away from it.
function Coop_LeaveGun(id)
	local p = System:GetEntity(id);
	local g = type(p) == "table" and p.current_mounted_weapon;
	if (type(g) ~= "table" or type(g.AbortUse) ~= "function") then return 0; end
	Coop_CallAs(p, g.AbortUse, { g; n = 1 });
	return 1;
end

-- Mounted guns: the game takes a player only when they touch the gun; players
-- 2-4 pressing USE within 2.2 m get the gun's own contact run for them.
function Coop_MountNearby(p, mp)
	if (p.current_mounted_weapon) then return 0; end
	local list = System:GetEntities();
	if (type(list) ~= "table") then return 0; end
	local best = nil;
	local bd = 2.2 * 2.2;
	for i, v in list do
		if (type(v) == "table" and v.CoopMounted and v.GetPos) then
			local vp = v:GetPos();
			local d = (vp.x - mp.x) * (vp.x - mp.x) + (vp.y - mp.y) * (vp.y - mp.y);
			if (d < bd and abs(vp.z - mp.z) < 2.5) then best = v; bd = d; end
		end
	end
	if (not best) then return 0; end
	local f = nil;
	if (type(best.Server) == "table" and best.GetState) then
		local st = best.Server[best:GetState()];
		if (type(st) == "table") then f = st.OnContact; end
	end
	if (type(f) ~= "function") then f = best.OnContactServer; end
	if (type(f) ~= "function") then
		if (Game.CoopTrack) then Game:CoopTrack("mounted gun "..tostring(best:GetName())..": no contact function to run"); end
		return 0;
	end
	-- the gun takes only someone standing on its spot: put them there first
	local gp = best:GetPos();
	local was = { x = mp.x, y = mp.y, z = mp.z };
	p:SetPos({ x = gp.x, y = gp.y, z = mp.z });
	p.cnt.use_pressed = 1;
	Coop_CallAs(p, f, { best, p; n = 2 });
	p.cnt.use_pressed = nil;
	if (not p.current_mounted_weapon) then p:SetPos(was); end
	if (Game.CoopTrack) then
		Game:CoopTrack(tostring(p:GetName()).." at mounted gun "..tostring(best:GetName()).." ("..format("%.1f", sqrt(bd)).." m): "..(p.current_mounted_weapon and "on it" or "not taken"));
	end
	if (p.current_mounted_weapon) then return 1; end
	return 0;
end

function Coop_MakeMountLog(f)
	return function(self, player, a, b)
		local r = %f(self, player, a, b);
		if (Game.CoopTrack and type(player) == "table" and player.GetName) then
			Game:CoopTrack("mounted gun "..tostring(self.GetName and self:GetName()).." gunner: "..tostring(player:GetName()));
		end
		return r;
	end
end

-- USE inside a vehicle: why it may not let them out (tracker).
function Coop_InVehicleUse(id)
	local p = System:GetEntity(id);
	if (type(p) ~= "table" or type(p.theVehicle) ~= "table" or not Game.CoopTrack) then return; end
	local v = p.theVehicle;
	local why = "getting out";
	if (type(v.Properties) == "table" and v.Properties.bLockUser == 1) then
		why = "the level locks this vehicle's seats (bLockUser 1): nobody gets out until the level lets them";
	elseif (VC and VC.CanGetOut and v.driverT and v.driverT.entity == p and VC.CanGetOut(v, v.driverT) == nil) then
		why = "the game says no room to get out here";
	end
	Game:CoopTrack(tostring(p:GetName()).." USE in "..tostring(v:GetName())..": "..why);
end

---------------------------------------------------------------------------
-- Self-tests (coop_selftest=ammo|ff|hud|gun|pads|join|team, CCoopManager::SelfTestCheck).
-- Each leaves its result in g_CoopTR (0 pass, 1 fail, 2 skipped) and g_CoopTRText.
function Coop_TR(r, s) g_CoopTR = r; g_CoopTRText = s; end

function Coop_SetAmmo(p, kind, n)
	local have, where = Coop_AmmoNow(p, kind);
	p.Ammo[kind] = n;
	if (where == "hand") then p.cnt.ammo = n; elseif (where == "grenade") then p.cnt.numofgrenades = n; end
	return have;
end

-- Player n takes a real ammo pickup made for the test: everybody's ammo must rise
-- alike; from a weapon a player dropped only theirs. All in one go, then as before.
function Coop_TestShare(n)
	if (g_CoopOn ~= 1 or type(g_CoopSlots) ~= "table") then Coop_TR(2, "needs two players"); return; end
	if (g_CoopShareAmmo ~= 1) then Coop_TR(2, "the option AMMO PICKUPS is on OWN"); return; end
	local who = nil;
	local was = {};
	for id, slot in g_CoopSlots do
		local p = System:GetEntity(id);
		if (type(p) == "table" and p.cnt and type(p.Ammo) == "table" and p.cnt.health > 0 and not p.theVehicle) then
			if (slot == n) then who = p; end
			was[id] = Coop_AmmoNow(p, "SMG");
		end
	end
	if (not who) then Coop_TR(2, "player "..n.." is not up on foot"); return; end
	local q = who:GetPos();
	local e = Server:SpawnEntity("AmmoSMG", { x = q.x, y = q.y, z = q.z + 0.5 });
	if (type(e) ~= "table" or type(e.Pick) ~= "function") then Coop_TR(2, "no ammo pickup could be made"); return; end
	local bad = "";
	local all = "";
	for own = 0, 1 do
		for id, a in was do Coop_SetAmmo(System:GetEntity(id), "SMG", 10); end
		if (own == 1) then g_CoopOwnDrop[e.id] = 1; else g_CoopOwnDrop[e.id] = nil; end
		BasePickup.AttemptPick(e, who, 1);
		local mine = Coop_AmmoNow(who, "SMG");
		if (mine <= 10) then bad = bad.." the picker got nothing;"; end
		for id, a in was do
			local now = Coop_AmmoNow(System:GetEntity(id), "SMG");
			if (own == 0) then all = all.." P"..g_CoopSlots[id].." 10 -> "..now; end
			if (own == 0 and now ~= mine) then bad = bad.." P"..g_CoopSlots[id].." has "..now.." instead of "..mine..";"; end
			if (own == 1 and id ~= who.id and now ~= 10) then bad = bad.." P"..g_CoopSlots[id].." got ammo from a dropped weapon;"; end
		end
	end
	g_CoopOwnDrop[e.id] = nil;
	for id, a in was do Coop_SetAmmo(System:GetEntity(id), "SMG", a); end
	Server:RemoveEntity(e.id);
	if (bad == "") then Coop_TR(0, "one ammo pickup:"..all.."; nothing from a dropped weapon"); else Coop_TR(1, "ammo pickup:"..all.." -"..bad); end
end

-- Player n takes a real health pack made for the test, with HEALTH PACKS on WHOLE
-- TEAM (all must gain alike) and on OWN (only the one who takes it).
function Coop_TestHeal(n)
	if (g_CoopOn ~= 1 or type(g_CoopSlots) ~= "table") then Coop_TR(2, "needs two players"); return; end
	local who = nil;
	local was = {};
	for id, slot in g_CoopSlots do
		local p = System:GetEntity(id);
		local down = g_CoopDownable and g_CoopDownable[id] == 0;
		if (type(p) == "table" and p.cnt and p.cnt.health > 0 and (not down) and not p.theVehicle) then
			if (slot == n) then who = p; end
			was[id] = p.cnt.health;
		end
	end
	if (not who) then Coop_TR(2, "player "..n.." is not up on foot"); return; end
	local q = who:GetPos();
	local x, y, z = q.x, q.y, q.z + 0.5;
	local opt = g_CoopShareHealth;
	local bad = "";
	local all = "";
	for on = 0, 1 do
		local e = Server:SpawnEntity("Health", { x = x, y = y, z = z });
		if (type(e) ~= "table" or type(e.Pick) ~= "function") then g_CoopShareHealth = opt; Coop_TR(2, "no health pack could be made"); return; end
		for id, h in was do System:GetEntity(id).cnt.health = 40; end
		g_CoopShareHealth = on;
		BasePickup.AttemptPick(e, who, 1);
		local mine = who.cnt.health;
		if (mine <= 40) then bad = bad.." the picker got nothing;"; end
		for id, h in was do
			local now = System:GetEntity(id).cnt.health;
			if (on == 1) then all = all.." P"..g_CoopSlots[id].." 40 -> "..now; end
			if (on == 1 and now ~= mine) then bad = bad.." P"..g_CoopSlots[id].." has "..now.." instead of "..mine..";"; end
			if (on == 0 and id ~= who.id and now ~= 40) then bad = bad.." P"..g_CoopSlots[id].." was healed with the option off;"; end
		end
		Server:RemoveEntity(e.id);
	end
	g_CoopShareHealth = opt;
	for id, h in was do System:GetEntity(id).cnt.health = h; end
	if (bad == "") then Coop_TR(0, "one health pack:"..all.."; option off: only the picker"); else Coop_TR(1, "health pack:"..all.." -"..bad); end
end

-- Friendly fire: blasts beside player n, made like those of the game's rockets and
-- grenades (only the shooter's id), and bullets, from every other player. Off: no
-- damage; on: damage. An enemy's blast and the player's own hurt either way.
-- A vehicle that one of the test's blasts sets off is not counted: its own blast hurts
-- everybody whoever hit it, friendly fire off or not (360: a Zodiac beside the players).
function Coop_FFHit(p, q, how, by, all)
	g_CoopFFTook = 0; g_CoopFFWho = p.id;
	local orig = Coop_OnDamageIn;
	if (type(orig) ~= "function") then return Coop_FFHitDo(p, q, how, by, all); end
	Coop_OnDamageIn = function(self, hit)
		local t = hit.target;
		if (type(t) ~= "table" or t.id ~= g_CoopFFWho or not t.cnt) then return %orig(self, hit); end
		local h = t.cnt.health;
		local r = %orig(self, hit);
		local s, w = hit.shooter, hit.weapon;
		if (not (type(s) == "table" and s.driverT) and not (type(w) == "table" and w.driverT)) then
			g_CoopFFTook = g_CoopFFTook + h - t.cnt.health;
		end
		return r;
	end
	Coop_FFHitDo(p, q, how, by, all);
	Coop_OnDamageIn = orig;
	return g_CoopFFTook;
end
function Coop_FFHitDo(p, q, how, by, all)
	-- (a blast reaches everybody close by: all of them whole again before each one,
	-- or the first player's round puts the others down and theirs are skipped)
	for id, w in all do
		local o = System:GetEntity(id);
		o.cnt.health = o.cnt.max_health; o.cnt.armor = 0;
	end
	if (how == "bullet") then
		GameRules:OnDamage({ target = p, shooter = by, damage = 20, damage_type = "normal", landed = 1, ipart = -1,
			dir = { x = 1, y = 0, z = 0 }, pos = p:GetPos(), target_material = Game:GetMaterialBySurfaceID(Game:GetMaterialIDByName("mat_flesh")) });
	elseif (how == "nade") then
		-- a real hand grenade of theirs, set off at once and weaker
		local g = Server:SpawnEntity("HandGrenade");
		if (type(g) ~= "table" or not g.Launch) then return 0; end
		g:Launch(nil, by, q, { x = 0, y = 0, z = 0 }, { x = 0, y = 0, z = -1 });
		g.ExplosionParams.damage = 60;
		g.ExplosionParams.impulsive_pressure = 1;
		g.deform_terrain = nil;
		g:GotoState("Exploding");
	else
		local e = { pos = q, damage = 60, rmin = 1, rmax = 3, radius = 3, impulsive_pressure = 1, shake_factor = 0,
			rmin_occlusion = 0.2, occlusion_res = 32, occlusion_inflate = 2, iImpactForceMul = 0, iImpactForceMulFinal = 0, iImpactForceMulFinalTorso = 0 };
		if (how == "table") then e.shooter = by; elseif (by) then e.shooterid = by.id; end
		Game:CreateExplosion(e);
	end
	return p.cnt.max_health - p.cnt.health;
end
function Coop_TestFF(n)
	if (g_CoopOn ~= 1 or type(g_CoopSlots) ~= "table") then Coop_TR(2, "needs two players"); return; end
	local p = nil;
	local was = {};
	for id, slot in g_CoopSlots do
		local o = System:GetEntity(id);
		if (type(o) == "table" and o.cnt and o.cnt.health > 1) then
			was[id] = { h = o.cnt.health, a = o.cnt.armor };
			if (slot == n and not o.theVehicle and (type(g_CoopDownable) ~= "table" or g_CoopDownable[id] ~= 0)) then p = o; end
		end
	end
	if (not p) then Coop_TR(2, "player "..n.." is not up on foot"); return; end
	local god, ff = g_CoopGod, g_CoopFriendlyFire;
	g_CoopGod = 0; g_CoopFriendlyFire = 0; g_CoopTestHit = 1;
	-- a side the blast reaches them from (no wall between); nobody's blast, like an enemy's
	local at = nil;
	local first = 0;
	local sides = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
	for i = 1, 4 do
		if (not at) then
			local g = p:GetPos();
			local q = { x = g.x + sides[i][1], y = g.y + sides[i][2], z = g.z + 1 };
			first = Coop_FFHit(p, q, "id", nil, was);
			if (first > 0) then at = q; end
		end
	end
	local bad = "";
	local all = "";
	local cnt = 0;
	if (at) then
		if (Coop_FFHit(p, at, "id", p, was) <= 0) then bad = bad.." their own blast did nothing;"; end
		local kinds = { "id", "table", "bullet", "nade" };
		local names = { "rocket/grenade", "blast with a shooter", "bullet", "hand grenade" };
		for id, w in was do
			if (id ~= p.id) then
				local o = System:GetEntity(id);
				for k = 1, 4 do
					g_CoopFriendlyFire = 0;
					local off = Coop_FFHit(p, at, kinds[k], o, was);
					g_CoopFriendlyFire = 1;
					local on = Coop_FFHit(p, at, kinds[k], o, was);
					cnt = cnt + 1;
					if (k == 1) then all = all.." P"..g_CoopSlots[id].." off "..format("%.0f", off).." on "..format("%.0f", on)..","; end
					if (off > 0) then bad = bad.." P"..g_CoopSlots[id].."'s "..names[k].." took "..format("%.0f", off).." with friendly fire off;"; end
					if (on <= 0) then bad = bad.." P"..g_CoopSlots[id].."'s "..names[k].." did nothing with friendly fire on;"; end
				end
			end
		end
	end
	g_CoopGod = god; g_CoopFriendlyFire = ff; g_CoopTestHit = 0;
	for id, w in was do
		local o = System:GetEntity(id);
		o.cnt.health = w.h; o.cnt.armor = w.a;
	end
	if (not at) then Coop_TR(2, "no blast reaches them here (walls close by)"); return; end
	if (cnt == 0) then Coop_TR(2, "nobody else is up"); return; end
	local t = "an enemy's blast "..format("%.0f", first)..", teammates' blasts:"..all.." "..cnt.." kinds of hits tried";
	if (bad == "") then Coop_TR(0, t); else Coop_TR(1, t.." -"..bad); end
end

-- Different health and armor for every player; a few seconds later each view's
-- bars must show their own player's.
function Coop_TestHudSet()
	g_CoopTestHud = {};
	for id, slot in g_CoopSlots do
		local p = System:GetEntity(id);
		if (type(p) == "table" and p.cnt and p.cnt.health > 1) then
			g_CoopTestHud[slot] = { h = p.cnt.health, a = p.cnt.armor };
			p.cnt.health = floor(p.cnt.max_health * (0.25 + 0.15 * slot));
			p.cnt.armor = floor(p.cnt.max_armor * (1 - 0.2 * slot));
		end
	end
end
function Coop_TestHudCheck(n)
	local w = nil; if (g_CoopTestHud) then w = g_CoopTestHud[n]; end
	local p = nil;
	if (type(g_CoopSlots) == "table") then for id, slot in g_CoopSlots do if (slot == n) then p = System:GetEntity(id); end end end
	if (not w or type(p) ~= "table") then Coop_TR(2, "player not up"); return; end
	local s = nil; if (g_CoopHudState) then s = g_CoopHudState[n]; end
	local h = 100 * p.cnt.health / p.cnt.max_health;
	local a = 100 * p.cnt.armor / p.cnt.max_armor;
	if (not s or not s.curr_health or not s.curr_armor) then
		Coop_TR(1, "this view has no HUD values of its own");
	else
		local t = "bars in this view: health "..format("%.0f", s.curr_health).." armor "..format("%.0f", s.curr_armor)..", the player has "..format("%.0f", h).." and "..format("%.0f", a);
		if (abs(s.curr_health - h) < 5 and abs(s.curr_armor - a) < 5) then Coop_TR(0, t); else Coop_TR(1, t); end
	end
	p.cnt.health = w.h;
	p.cnt.armor = w.a;
end

-- A free mounted gun of the level for player id (not one on a vehicle).
function Coop_TestGunOn(id)
	local p = System:GetEntity(id);
	g_CoopTestGun = nil;
	if (type(p) ~= "table" or not p.cnt or p.cnt.health <= 1 or p.theVehicle) then Coop_TR(2, "player not up on foot"); return; end
	local list = System:GetEntities();
	for i, v in list do
		if (not g_CoopTestGun and type(v) == "table" and v.CoopMounted and v.SetGunner and not v.isBound and not v.user and v.GetState and v:GetState() == "Idle") then g_CoopTestGun = v; end
	end
	if (not g_CoopTestGun) then Coop_TR(2, "no free mounted gun in this level (Fort and the Carrier deck have some)"); return; end
	g_CoopTestGun:SetGunner(p);
	if (p.current_mounted_weapon == g_CoopTestGun) then Coop_TR(0, "on "..tostring(g_CoopTestGun:GetName())); else Coop_TR(1, "could not be put on "..tostring(g_CoopTestGun:GetName())); end
end
-- the gun has let go
function Coop_TestGunFree()
	if (not g_CoopTestGun) then Coop_TR(2, "no gun was used"); return; end
	if (g_CoopTestGun.user) then Coop_TR(1, tostring(g_CoopTestGun:GetName()).." still holds its gunner"); return; end
	Coop_TR(0, tostring(g_CoopTestGun:GetName()).." is free again");
end

-- Self-test "seats": the free car (boat = 0) or boat (1) nearest to player id; a driver for it.
function Coop_TestVehicle(id, boat)
	local p = System:GetEntity(id);
	local list = System:GetEntities();
	g_CoopTestVeh = 0;
	if (type(p) ~= "table" or type(list) ~= "table" or type(VC) ~= "table") then return; end
	local p0 = p:GetPos();
	local x, y = p0.x, p0.y;
	local bd = nil;
	for i, v in list do
		if (type(v) == "table" and type(v.driverT) == "table" and type(v.passengersTT) == "table" and v.GetPos and not v.bParaglider and v.bExploded ~= 1) then
			local isb = 0;
			if (v.IsBoat) then isb = 1; end
			local free = not v.driverT.entity and not (type(v.gunnerT) == "table" and v.gunnerT.entity);
			for k, s in v.passengersTT do
				if (type(s) == "table" and s.entity) then free = nil; end
			end
			if (type(v.Properties) == "table" and v.Properties.bUsable == 0) then free = nil; end
			if (type(v.PropertiesInstance) == "table" and v.PropertiesInstance.bUsable == 0) then free = nil; end
			if (isb == boat and free and VC.VehicleUsable(v)) then
				local vp = v:GetPos();
				local d = (vp.x - x) * (vp.x - x) + (vp.y - y) * (vp.y - y);
				if (not bd or d < bd) then bd = d; g_CoopTestVeh = v.id; end
			end
		end
	end
end
-- the nearest free Buggy (the self-test "gunseat")
function Coop_TestBuggy(id)
	local p = System:GetEntity(id);
	g_CoopTestVeh = 0;
	if (type(p) ~= "table" or type(VC) ~= "table") then return; end
	local p0 = p:GetPos();
	local bd = nil;
	for i, v in System:GetEntities() do
		if (Coop_IsGunCar(v) and v.GetPos and v.bExploded ~= 1 and not v.driverT.entity and not (v.gunnerT and v.gunnerT.entity)
			and VC.VehicleUsable(v)) then
			local free = 1;
			for k, s in v.passengersTT do
				if (type(s) == "table" and s.entity) then free = nil; end
			end
			if (free) then
				local vp = v:GetPos();
				local d = (vp.x - p0.x) * (vp.x - p0.x) + (vp.y - p0.y) * (vp.y - p0.y);
				if (not bd or d < bd) then bd = d; g_CoopTestVeh = v.id; end
			end
		end
	end
end
function Coop_TestDrive(vid, pid)
	local v, p = System:GetEntity(vid), System:GetEntity(pid);
	if (type(v) ~= "table" or type(p) ~= "table" or type(v.driverT) ~= "table" or v.driverT.entity or p.theVehicle) then return; end
	if (p.cnt) then p.cnt.use_pressed = nil; end
	v.driverT.entity = p;
	Coop_CallAs(p, VC.AddUserT, { v, v.driverT; n = 2 });
end

-- Self-test "saves": every taken seat of the vehicle to this state (2 = sits, 4 = climbing out).
function Coop_TestSeatStates(vid, st)
	local v = System:GetEntity(vid);
	if (type(v) ~= "table") then return; end
	if (type(v.driverT) == "table" and v.driverT.entity) then v.driverT.state = st; end
	if (type(v.gunnerT) == "table" and v.gunnerT.entity) then v.gunnerT.state = st; end
	if (type(v.passengersTT) == "table") then
		for k, s in v.passengersTT do
			if (type(s) == "table" and s.entity) then s.state = st; end
		end
	end
end

-- Self-test "mix" (CoopMix.cpp).
-- the ladder nearest to player id: onto it, 1.5 m up
function Coop_TestLadder(id)
	local p = System:GetEntity(id);
	g_CoopTestLad = nil;
	if (type(p) ~= "table" or not p.cnt or p.cnt.health <= 1 or p.theVehicle) then Coop_TR(2, "player not up on foot"); return; end
	local bd = nil;
	for i, v in System:GetEntities() do
		if (type(v) == "table" and v.type == "Ladder" and type(v.OnEnterArea) == "function" and v.GetPos and v.GetBBox) then
			local d, dz = Coop_Dist(p, v);
			if (not bd or d + dz < bd) then bd = d + dz; g_CoopTestLad = v; end
		end
	end
	if (not g_CoopTestLad) then Coop_TR(2, "no ladder in this level"); return; end
	local q = g_CoopTestLad:GetPos();
	local to = { x = q.x, y = q.y, z = q.z };
	local b = g_CoopTestLad:GetBBox();
	if (type(b) == "table" and b.min and b.max) then to.x = b.max.x + 0.35; to.z = b.min.z + 1.5; end
	p:SetPos(to);
	Coop_CallAs(p, g_CoopTestLad.OnEnterArea, { g_CoopTestLad, p; n = 2 });
	Coop_TR(0, "ladder "..tostring(g_CoopTestLad:GetName()));
end
-- the ladder's own "left" event, late
function Coop_TestLadderLate(id)
	local p = System:GetEntity(id);
	if (type(p) == "table" and g_CoopTestLad) then Coop_CallAs(p, g_CoopTestLad.OnLeaveArea, { g_CoopTestLad, p; n = 2 }); end
end
-- has vehicle vid a driver?
function Coop_TestDriver(vid)
	local v = System:GetEntity(vid);
	if (type(v) ~= "table" or type(v.driverT) ~= "table") then Coop_TR(2, "the vehicle is gone"); return; end
	if (v.driverT.entity) then Coop_TR(1, "its driver's seat is still taken"); else Coop_TR(0, "its driver's seat is free"); end
end
-- a weapon pickup touches the body of downed player id
function Coop_TestPickDown(id)
	local p = System:GetEntity(id);
	if (type(p) ~= "table" or type(BasePickup) ~= "table") then Coop_TR(2, "player not there"); return; end
	local n0, own = Coop_Weapons(p);
	Coop_FindWeaponPickups();
	local v = nil;
	for pid, one in g_CoopWpnPickups do
		local e = System:GetEntity(pid);
		if (not v and Coop_IsWeaponPickup(e) and e:GetState() == "Active") then v = e; end
	end
	if (not v) then Coop_TR(2, "no weapon lies in this level now"); return; end
	BasePickup.AttemptPick(v, p, 1);
	if (v:GetState() ~= "Active") then Coop_TR(1, "the body picked up "..tostring(v:GetName())); else Coop_TR(0, tostring(v:GetName()).." stays down"); end
end

-- Test driver (CoopRoute.cpp): is the pickup still lying there; hand it over.
function Coop_RoutePickThere(id)
	local e = System:GetEntity(id);
	if (type(e) ~= "table") then return 0; end
	if (e.GetState and e:GetState() ~= "Active" and e:GetState() ~= "Dropped") then return 0; end
	return 1;
end
function Coop_RoutePick(id, pid)
	local e, p = System:GetEntity(id), System:GetEntity(pid);
	if (type(e) == "table" and type(p) == "table" and type(BasePickup) == "table") then BasePickup.AttemptPick(e, p, 1); end
end
-- Runs under real conditions: a carried gun with bullets left, the one in hand first
-- (g_CoopRoutePick, 0 = none), and how many guns there are (g_CoopRouteGuns).
g_CoopGunNames = { "AG36", "M4", "OICW", "MP5", "P90", "M249", "Falcon", "Shotgun", "SniperRifle" };
function Coop_RouteBullets(pid)
	g_CoopRoutePick = 0; g_CoopRouteGuns = 0; g_CoopRouteKind = nil;
	local p = System:GetEntity(pid);
	if (type(p) ~= "table" or not p.cnt or type(p.Ammo) ~= "table") then return; end
	local n, own = Coop_Weapons(p);
	local hand = nil; if (type(p.cnt.weapon) == "table") then hand = p.cnt.weapon.name; end
	for i, name in g_CoopGunNames do
		local def, c = WeaponClassesEx[name], getglobal(name);
		if (own[name] and type(def) == "table" and type(c) == "table" and type(c.FireParams) == "table" and type(c.FireParams[1]) == "table") then
			g_CoopRouteGuns = g_CoopRouteGuns + 1;
			local kind = c.FireParams[1].AmmoType;
			if (not g_CoopRouteKind) then g_CoopRouteKind = kind; end
			local clip = 0;
			local st = nil; if (type(p.WeaponState) == "table") then st = p.WeaponState[def.id]; end
			if (type(st) == "table" and type(st.AmmoInClip) == "table") then clip = st.AmmoInClip[1] or 0; end
			if (hand == name and p.cnt.firemode == 0) then clip = p.cnt.ammo_in_clip or 0; end
			if (clip + (Coop_AmmoNow(p, kind) or 0) > 0 and (g_CoopRoutePick == 0 or hand == name)) then g_CoopRoutePick = def.id; end
		end
	end
end
-- nothing to be found near: 60 rounds for the first gun, from the test
function Coop_RouteAmmo(pid)
	Coop_RouteBullets(pid);
	if (g_CoopRouteKind) then Coop_SetAmmo(System:GetEntity(pid), g_CoopRouteKind, 60); end
end
-- a trigger that works once and has gone off
-- The runner's escort: the nearest enemy who fights a player or the one being
-- escorted, within 60 m of her, dies by player slot's hand.
function Coop_RouteGuard(id, slot)
	local v = System:GetEntity(id);
	if (type(v) ~= "table" or not v.GetPos or type(g_CoopSlots) ~= "table") then return; end
	local q = v:GetPos();
	local x = q.x; local y = q.y;
	local best = nil; local bd = 3600;
	local list = System:GetEntities();
	if (type(list) ~= "table") then return; end
	for i, o in list do
		if (type(o) == "table" and o ~= v and o.id and not g_CoopSlots[o.id] and type(o.Behaviour) == "table" and type(o.Properties) == "table"
			and o.Properties.species and type(v.Properties) == "table" and o.Properties.species ~= v.Properties.species
			and type(o.cnt) ~= "nil" and o.GetPos and (o.cnt.health or 0) > 0 and o.Properties.bInvulnerable ~= 1) then
			local t = AI:GetAttentionTargetOf(o.id);
			if (type(t) == "table" and t.id and (t == v or g_CoopSlots[t.id])) then
				q = o:GetPos();
				local d = (q.x - x) * (q.x - x) + (q.y - y) * (q.y - y);
				if (d < bd) then bd = d; best = o; end
			end
		end
	end
	if (best) then Coop_KillNamed(best, tostring(best:GetName()), slot); end
end

-- A weapon pickup whose weapon this player does not carry? (With full slots only its
-- ammo is taken, the weapon stays.)
function Coop_RouteLacks(id, pid)
	local e, p = System:GetEntity(id), System:GetEntity(pid);
	if (type(e) ~= "table" or type(p) ~= "table" or type(e.weapon) ~= "string") then return 0; end
	local n, own = Coop_Weapons(p);
	if (own[e.weapon]) then return 0; end
	return 1;
end

-- Does the player carry the weapon this pickup holds?
function Coop_RouteOwns(id, pid)
	local e, p = System:GetEntity(id), System:GetEntity(pid);
	if (type(e) ~= "table" or type(p) ~= "table" or type(e.weapon) ~= "string") then return 0; end
	local n, own = Coop_Weapons(p);
	if (own[e.weapon]) then return 1; end
	return 0;
end

-- A helicopter shot down?
function Coop_RouteDown(id)
	local e = System:GetEntity(id);
	if (type(e) ~= "table" or e.bExploded == 1) then return 1; end
	return 0;
end

-- A chain of the level: cut already, or no chain at all (1), hanging (0)?
function Coop_RouteChainCut(id)
	if (Coop_ChainOf(id)) then return 0; end
	return 1;
end

function Coop_RouteTrigDone(id)
	local e = System:GetEntity(id);
	if (type(e) == "table" and type(e.Properties) == "table" and e.Properties.bTriggerOnce == 1 and e.bTriggered == 1) then return 1; end
	return 0;
end
function Coop_RouteBox(id)
	local e = System:GetEntity(id);
	g_CoopRouteBX = 0; g_CoopRouteBY = 0; g_CoopRouteBZ = 0;
	if (type(e) ~= "table" or type(e.Properties) ~= "table") then return; end
	local d = e.Properties;
	if (type(d.DimX) == "number" and type(d.DimY) == "number" and type(d.DimZ) == "number") then g_CoopRouteBX = d.DimX; g_CoopRouteBY = d.DimY; g_CoopRouteBZ = d.DimZ; end
end

-- Does trigger id wait for USE from player pid, who stands in it (CCoopManager::AtUseTrigger)?
function Coop_AtUseTrigger(id, pid)
	local t, p = System:GetEntity(id), System:GetEntity(pid);
	if (type(t) ~= "table" or type(p) ~= "table" or type(t.Properties) ~= "table" or not t.GetState) then return 0; end
	local d = t.Properties;
	-- (Properties.bEnabled is only how it starts: one the level turns on later is "Empty" then)
	if (d.bActivateWithUseButton ~= 1 or d.bOnlyAI == 1 or d.bInVehicleOnly == 1) then return 0; end
	local st = t:GetState();
	if (st ~= "Empty" and st ~= "OccupiedUse") then return 0; end
	if (d.bTriggerOnce == 1 and t.bTriggered == 1) then return 0; end
	-- a card slot without the card: the vehicle may have the button
	if (t.bLocked ~= nil and t.bLocked ~= 0 and d.iNeededKey and not (type(p.keycards) == "table" and p.keycards[d.iNeededKey] == 1)) then return 0; end
	if (Coop_AtTrigger(t, p)) then return 1; end
	return 0;
end

-- Player p at trigger t: the game counts them as inside, or their body reaches its box.
function Coop_AtTrigger(t, p)
	local d = t.Properties;
	local q = t:GetPos();
	local x = q.x; local y = q.y; local z = q.z;
	local m = p:GetPos();
	local g = 0.4;
	if (type(t.CoopIn) == "table" and t.CoopIn[p.id]) then g = 0.9; end   -- (0.9: never somebody who has been moved away)
	if (abs(m.x - x) > d.DimX / 2 + g or abs(m.y - y) > d.DimY / 2 + g or m.z > z + d.DimZ / 2 or m.z + 1.8 < z - d.DimZ / 2) then return nil; end
	return 1;
end

-- Two players at one button or card slot. The game's trigger knows one user (Who, the
-- first who came in) and looks at their USE only; here another player presses it
-- (press 1), or gets its text (press 0). Also for a button the level switched on while
-- somebody stood there: nobody "came in" then. g_CoopTrig: 1 pressed, 2 has a text.
function Coop_SharedUse(id, pid, press)
	g_CoopTrig = 0; g_CoopTrigText = nil;
	local t, p = System:GetEntity(id), System:GetEntity(pid);
	if (type(t) ~= "table" or type(p) ~= "table" or type(t.Properties) ~= "table" or not t.GetState or not p.cnt) then return; end
	local d = t.Properties;
	if (d.bActivateWithUseButton ~= 1 or d.bOnlyAI == 1 or d.bOnlySpecialAI == 1 or d.bInVehicleOnly == 1) then return; end
	-- (Properties.bEnabled is only how it starts: off now = "Inactive")
	local st = t:GetState();
	if (st ~= "Empty" and st ~= "OccupiedUse") then return; end
	if (d.bTriggerOnce == 1 and t.bTriggered == 1) then return; end
	if (st == "OccupiedUse" and t.Who == p) then return; end   -- the game's own turn
	if (not Coop_AtTrigger(t, p)) then return; end
	if (press ~= 1) then
		g_CoopTrig = 2; g_CoopTrigText = d.TextInstruction;
		return;
	end
	local key = nil;
	if (t.Event_Unlocked and t.bLocked and t.bLocked ~= 0) then
		key = d.iNeededKey;
		if (type(p.keycards) ~= "table" or p.keycards[key] ~= 1) then
			Coop_Log("P"..tostring(Coop_Slot(p)).." has no card for "..tostring(t:GetName()));
			return;
		end
	end
	local who = nil;
	if (st == "OccupiedUse" and type(t.Who) == "table") then who = Coop_Slot(t.Who); end
	Coop_Log("P"..tostring(Coop_Slot(p)).." presses "..tostring(t:GetName())..((who and ", P"..who.." stood there first") or ", nobody had come in"));
	t.Who = p;
	if (key) then
		if (d.bKeepKeycardAfterUse == 0) then p.keycards[key] = 0; end
		t:Event_Unlocked(t);
	end
	local inside = type(t.CoopIn) == "table" and t.CoopIn[pid];
	t:GotoState("Occupied");
	-- nobody inside who could walk out of it again: it is let go by itself
	if (not inside and d.bKillOnTrigger ~= 1) then t:SetTimer(1000); end
	g_CoopTrig = 1;
end

-- Self-test "shared": a button or card slot of the level is lent for the test. It is
-- moved to x y z with none of its effects, and gets everything back at the end.
function Coop_ShTest(id, op, x, y, z)
	local t = System:GetEntity(id);
	g_CoopShOk = 0;
	if (type(t) ~= "table" or type(t.Properties) ~= "table" or not t.GetState) then return; end
	local d = t.Properties;
	if (op == "free") then
		local st = t:GetState();
		if (d.bActivateWithUseButton == 1 and d.bOnlyAI ~= 1 and d.bInVehicleOnly ~= 1 and t.bTriggered ~= 1 and (st == "Empty" or st == "Inactive")) then g_CoopShOk = 1; end
		return;
	end
	if (op == "begin") then
		local s = { id = id, st = t:GetState(), trig = t.bTriggered, lock = t.bLocked, ev = t.Events, d = {}, cards = {} };
		for k, v in d do s.d[k] = v; end
		local q = t:GetPos();
		s.x = q.x; s.y = q.y; s.z = q.z;
		if (t.Event_Unlocked) then
			for pid, slot in g_CoopSlots do
				local p = System:GetEntity(pid);
				if (type(p) == "table" and type(p.keycards) == "table") then s.cards[pid] = p.keycards[d.iNeededKey] or 0; end
			end
		end
		g_CoopSh = s;
		t.Events = {};
		d.ScriptCommand = ""; d.PlaySequence = ""; d.aianchorAIAction = "";
		d.DimX = 0.6; d.DimY = 0.6; d.DimZ = 0.6;
		d.EnterDelay = 0; d.ExitDelay = 0; d.bKillOnTrigger = 0; d.bTriggerOnce = 1;
		d.TextInstruction = "@insert_keycard";
		t:SetPos({ x = x, y = y, z = z });
		g_CoopShOk = 1;
		return;
	end
	local s = g_CoopSh;
	if (type(s) ~= "table" or s.id ~= id) then return; end
	if (op == "off" or op == "on") then
		-- as it is when a level starts: switched off, or working and empty
		if (op == "on") then d.bEnabled = 1; else d.bEnabled = 0; end
		t.CoopIn = nil;
		t:OnReset();
		Coop_ShCards(t, s, 1);
		g_CoopShOk = 1;
	elseif (op == "switch") then
		t:Event_Enable(t);   -- (what the level does to one that starts switched off)
		g_CoopShOk = 1;
	elseif (op == "look") then
		g_CoopShWho = 0; g_CoopShIn = 0; g_CoopShDone = 0;
		if (type(t.Who) == "table") then g_CoopShWho = Coop_Slot(t.Who) or 0; end
		if (type(t.CoopIn) == "table") then for k, v in t.CoopIn do g_CoopShIn = g_CoopShIn + 1; end end
		if (t.bTriggered == 1 and t.Entered == 1 and t:GetState() == "Occupied" and not (t.Event_Unlocked and t.bLocked ~= 0)) then g_CoopShDone = 1; end
		g_CoopShOk = 1;
	elseif (op == "end") then
		for k, v in s.d do d[k] = v; end
		t:SetPos({ x = s.x, y = s.y, z = s.z });
		t.CoopIn = nil;
		t:OnReset();
		t.bTriggered = s.trig; t.bLocked = s.lock;
		if (t:GetState() ~= s.st) then t:GotoState(s.st); end
		t.Events = s.ev;
		Coop_ShCards(t, s, nil);
		g_CoopSh = nil;
		g_CoopShOk = 1;
	end
end

-- The card of slot t: one for everybody (n), or as it was (nil).
function Coop_ShCards(t, s, n)
	if (not t.Event_Unlocked) then return; end
	local key = t.Properties.iNeededKey;
	for pid, v in s.cards do
		local p = System:GetEntity(pid);
		if (type(p) == "table" and type(p.keycards) == "table") then p.keycards[key] = n or v; end
		if (type(g_CoopInv) == "table" and type(g_CoopInv.keycards) == "table") then g_CoopInv.keycards[key] = n or v; end
	end
end

-- Self-test "mix": the glider nearest to player id that nobody flies (g_CoopTestVeh, 0 = none).
function Coop_TestGlider(id)
	local p = System:GetEntity(id);
	local list = System:GetEntities();
	g_CoopTestVeh = 0;
	if (type(p) ~= "table" or type(list) ~= "table") then return; end
	local bd = nil;
	for i, v in list do
		if (type(v) == "table" and v.bParaglider and type(v.driverT) == "table" and v.GetPos) then
			local taken = type(v.driverT.entity) == "table" and v.driverT.entity.theVehicle == v;
			local d, dz = Coop_Dist(p, v);
			if (not taken and (not bd or d + dz < bd)) then bd = d + dz; g_CoopTestVeh = v.id; end
		end
	end
end
