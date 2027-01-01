-- Far Cry co-op: online play, the scripts' part of the vehicle test (CoopNetTestCars.inl).
-- Loaded only while a test with two PCs runs. After an edit: python3 tools/coop_lua_to_inl.py
-- Lua 4: no "local function", upvalues with %.

Coop_NT_Version = 1;

-- The seats of a vehicle in one order: 1 = driver, 2 = gunner, 3 and on = passengers.
function Coop_NT_SeatOf(v, k)
	if (type(v) ~= "table") then return nil; end
	if (k == 1) then return v.driverT; end
	if (k == 2) then
		if (v.gunnerT ~= v.driverT) then return v.gunnerT; end
		return nil;
	end
	if (type(v.passengersTT) ~= "table" or not v.passengerLimit or k - 2 > v.passengerLimit) then return nil; end
	return v.passengersTT[k - 2];
end

-- g_NTF: 1 there, 4 a wreck. g_NTS: who sits where ("seat=entity ").
function Coop_NT_Look(id)
	g_NTF = 0;
	g_NTS = "";
	local v = System:GetEntity(id);
	if (type(v) ~= "table") then return; end
	g_NTF = 1;
	if (v.bExploded == 1) then g_NTF = g_NTF + 4; end
	local n = 2 + (v.passengerLimit or 0);
	for k = 1, n do
		local t = Coop_NT_SeatOf(v, k);
		if (type(t) == "table" and type(t.entity) == "table" and t.entity.id) then g_NTS = g_NTS..k.."="..t.entity.id.." "; end
	end
end

-- All vehicles of the level: "id why;", why = - when a player can use it.
function Coop_NT_List()
	g_NTList = "";
	local list = System:GetEntities();
	if (type(list) ~= "table") then return; end
	for i, v in list do
		if (type(v) == "table" and type(v.driverT) == "table" and v.GetPos and v.id and v.cnt and v.cnt.SetVehicleEngineHealth) then
			local why = "-";
			if (v.bExploded == 1) then why = "a_wreck_already"; end
			if (type(v.Properties) == "table" and v.Properties.bUsable == 0) then why = "not_usable_in_the_original_game"; end
			if (type(v.PropertiesInstance) == "table" and v.PropertiesInstance.bUsable == 0) then why = "not_usable_in_the_original_game"; end
			if (type(v.Properties) == "table" and v.Properties.bLockUser == 1) then why = "nobody_drives_it_in_the_original_game_(its_seats_are_locked)"; end
			if (why == "-" and not v.bParaglider and VC.VehicleUsable(v) == nil) then why = "a_boat_out_of_the_water"; end
			g_NTList = g_NTList..v.id.." "..why..";";
		end
	end
end

-- g_NTSeats = how many seats, g_NTGun: 1 = a gunner's seat.
function Coop_NT_Seats(id)
	g_NTSeats = 0;
	g_NTGun = 0;
	g_NTCar = 0;
	local v = System:GetEntity(id);
	if (type(v) ~= "table" or type(v.driverT) ~= "table") then return; end
	g_NTSeats = 2 + (v.passengerLimit or 0);
	if (v.IsCar) then g_NTCar = 1; end
	if (v.bParaglider) then return; end
	-- (the Buggy: the driver's gun until somebody takes the gun seat)
	if (type(Coop_IsGunCar) == "function" and Coop_IsGunCar(v) and Coop_GunSeat(v)) then g_NTGun = 3; return; end
	if (type(Coop_NT_SeatOf(v, 2)) == "table") then g_NTGun = 1; end
end

-- g_CoopTestVeh = the nearest free car whose gun the driver fires and that can have a gun
-- seat (the Buggy), its seat made; 0 = none.
function Coop_NT_GunCar(pid)
	g_CoopTestVeh = 0;
	local p = System:GetEntity(pid);
	local list = System:GetEntities();
	if (type(p) ~= "table" or type(list) ~= "table" or type(Coop_IsGunCar) ~= "function") then return; end
	local a = p:GetPos();
	a = { x = a.x, y = a.y, z = a.z };
	local best, bestD;
	for i, v in list do
		if (type(v) == "table" and v.GetPos and v.id and v.cnt and Coop_IsGunCar(v) and v.bExploded ~= 1
			and not (type(v.Properties) == "table" and (v.Properties.bUsable == 0 or v.Properties.bLockUser == 1))) then
			Coop_NT_Look(v.id);
			if (g_NTS == "") then
				local b = v:GetPos();
				local d = (a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y) + (a.z - b.z) * (a.z - b.z);
				if (not bestD or d < bestD) then best = v; bestD = d; end
			end
		end
	end
	if (best and Coop_GunSeat(best)) then g_CoopTestVeh = best.id; end
end

-- The crew the level put there gets out.
function Coop_NT_Clear(id)
	local v = System:GetEntity(id);
	if (type(v) ~= "table" or type(v.driverT) ~= "table") then return; end
	Coop_NT_Look(id);
	if (g_NTS == "") then return; end
	Game:CoopTrack("net test: its crew gets out first: "..g_NTS);
	VC.EveryoneOutForce(v);
	if (VC.AIDriver) then VC.AIDriver(v, 0); end
end

-- Player pid into seat k of vehicle id, out of the seat they have.
function Coop_NT_Seat(id, pid, k)
	local v, p = System:GetEntity(id), System:GetEntity(pid);
	local t = Coop_NT_SeatOf(v, k);
	if (type(t) ~= "table" or type(p) ~= "table") then Coop_TR(2, "no seat "..k); return; end
	if (v.bExploded == 1) then Coop_TR(2, "it is a wreck"); return; end
	if (t.entity == p) then Coop_TR(0, "sits there already"); return; end
	if (t.entity) then Coop_TR(2, "seat "..k.." is taken"); return; end
	if (type(p.theVehicle) == "table") then Coop_LeaveVehicle(pid); end
	if (p.theVehicle) then Coop_TR(1, "did not get out of the seat before"); return; end
	if (p.cnt) then p.cnt.use_pressed = nil; end
	p.lasttouchedvehicle = nil;
	t.entity = p;
	Coop_CallAs(p, VC.AddUserT, { v, t; n = 2 });
	if (p.theVehicle ~= v) then
		if (t.entity == p) then t.entity = nil; end
		Coop_TR(1, "the game did not seat them in seat "..k);
		return;
	end
	Coop_TR(0, "seat "..k);
end

-- What the vehicle still holds itself (its rounds are with whoever has its gun).
function Coop_NT_Ammo(id)
	local v = System:GetEntity(id);
	g_NTAmmo = "vehicle has none";
	if (type(v) == "table" and type(v.Ammo) == "table") then
		g_NTAmmo = "vehicle holds "..tostring(v.Ammo["VehicleMG"]).." bullets, "..tostring(v.Ammo["VehicleRocket"]).." rockets";
	end
end

function Coop_NT_Boom(id)
	local v = System:GetEntity(id);
	if (type(v) == "table" and v.bExploded ~= 1) then VC.KillSelf(v); end
end
