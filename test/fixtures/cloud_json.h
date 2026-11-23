// SYNTHESIZED cloud JSON (written by us from the documented recipeVo fields; no real account data).
#pragma once

// A bare list row: Studio, xDripper, grinder on 53, rpm 100, two spiral pours.
#define J_ROW_OK R"({"tableId":4242,"theName":"Synthetic Washed","dose":"16.00","grinderSize":53,"isSetGrinderSize":1,
 "rpm":100,"grandWater":15,"cupType":2,"adaptedModel":1,"theColor":"#A0C4EF","isEnableBypassWater":2,
 "shareRecipeLink":"https://share-h5.xbloom.com/?id=AbC%2Fd12&x=1",
 "podsVo":{"huge":"ignored"},
 "pourList":[{"volume":45,"temperature":93,"flowRate":3.0,"pausing":40,"pattern":2,"isEnableVibrationBefore":1,"isEnableVibrationAfter":2},
             {"volume":195,"temperature":91,"flowRate":3.2,"pausing":5,"pattern":3,"isEnableVibrationBefore":2,"isEnableVibrationAfter":2}]})"

// Template pieces for grinder cases (pours fixed, grinder fields substituted by the test).
#define J_ROW_GRINDER(fields) "{\"tableId\":1,\"theName\":\"G\",\"dose\":15,\"cupType\":2," fields \
  ",\"pourList\":[{\"volume\":100,\"temperature\":92,\"flowRate\":3.0,\"pausing\":5,\"pattern\":2}]}"

#define J_ROW_POURSTR R"({"tableId":2,"theName":"Str","dose":15,"cupType":2,"isSetGrinderSize":2,
 "pourDataJSONStr":"[{\"volume\":120,\"temperature\":99.4,\"flowRate\":3.0,\"pausing\":0,\"pattern\":2}]"})"

#define J_ROW_BYPASS R"({"tableId":3,"theName":"Bypass","dose":15,"cupType":2,"isSetGrinderSize":2,
 "isEnableBypassWater":1,"bypassVolume":40,"bypassTemp":85,
 "pourList":[{"volume":200,"temperature":92,"flowRate":3.0,"pausing":0,"pattern":2}]})"

#define J_ROW_TEA R"({"tableId":4,"theName":"Tea","dose":15,"cupType":4,"isSetGrinderSize":2,
 "pourList":[{"volume":200,"temperature":85,"flowRate":3.0,"pausing":0,"pattern":2}]})"

#define J_ROW_ORIGINAL R"({"tableId":5,"theName":"Orig","dose":15,"cupType":2,"adaptedModel":2,"isSetGrinderSize":1,"grinderSize":20,
 "pourList":[{"volume":200,"temperature":92,"flowRate":3.0,"pausing":0,"pattern":2}]})"

#define J_LOGIN_OK R"({"result":"success","token":"tok%2Fen%2Bxyz","member":{"tableId":777,"email":"someone@example.invalid"}})"
#define J_LOGIN_BAD R"({"result":"fail","info":"Account or password is incorrect"})"
#define J_LOGIN_NOTOKEN R"({"result":"success","member":{"tableId":777}})"

#define J_DETAIL R"({"result":"success","shareMemberName":"Someone","recipeVo":{"tableId":9,"theName":"Shared","dose":15,
 "cupType":2,"isSetGrinderSize":1,"grinderSize":50,"rpm":90,
 "pourList":[{"volume":100,"temperature":92,"flowRate":3.0,"pausing":0,"pattern":2},{"volume":140,"temperature":92,"flowRate":3.0,"pausing":0,"pattern":2}]}})"
