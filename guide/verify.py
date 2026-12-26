import sys, asyncio
from pathlib import Path
from guide import Observation, preview, plan, muse_spec

def test_logic():
    for rule in ["stop","report","left","right"]:
        for scene in ("stale","unknown","lost","blocked","near"):
            steps = preview("come",rule,scene)["steps"]
            assert steps[0]=="停止" and len(steps)==2 and not steps[1].endswith("旋回")
        assert preview("stop",rule,"clear")["steps"]==["停止"]
        assert preview("come",rule,"clear")["steps"][0]=="短く前進"
    assert preview("come","left","left_clear")["steps"][1]=="左に短く旋回"
    assert preview("come","left","right_clear")["steps"][1]=="旋回する空間を確認できない"
    assert preview("come","right","right_clear")["steps"][1]=="右に短く旋回"
    assert preview("come","report","blocked")["steps"][1]=="障害物を検知したと知らせる"
    assert plan(Observation(0,80,float("nan")))[0]=="停止"
    for cmd in [("run","right","clear"),("come","pass","clear"),("come","left","fast")]:
        try: preview(*cmd)
        except ValueError: continue
        raise AssertionError(cmd)
    print("OK  行動条件と停止")

def test_tags():
    from tags import cv2, np, family, locate
    m = cv2.aruco.generateImageMarker(family,0,48)
    t = cv2.aruco.generateImageMarker(family,1,96)
    for rotation,angle in enumerate([0,90,180,-90]):
        src = np.full((1000,600),255,np.uint8)
        src[776:824,276:324]=np.rot90(m,rotation)
        assert locate(src)["result"]=="停止"
        src[112:208,252:348]=t
        result = locate(src)
        assert abs((result["clockwise_deg"]-angle+180)%360-180)<1, result
        assert abs(result["center_distance_cm"]-40)<1, result
        src[250:346,252:348]=t
        assert locate(src)["result"]=="停止"
    print("OK  見本の目印の距離・4方向・見失い・重複")

async def test_mcp():
    from mcp import ClientSession, StdioServerParameters
    from mcp.client.stdio import stdio_client
    params = StdioServerParameters(command=sys.executable,args=[str(Path(__file__).with_name('preview_mcp.py'))])
    async with stdio_client(params) as (reader,writer):
        async with ClientSession(reader,writer) as client:
            await client.initialize()
            tools = await client.list_tools()
            assert [t.name for t in tools.tools]==["bugc_preview"]
            r = await client.call_tool('bugc_preview',{"action":"come","rule":"right","scene":"right_clear"})
            assert not r.isError and "右に短く旋回" in r.content[0].text, r
    print("OK  MCP stdio")

def test_muse():
    from musegadget import commands, executor
    cmd=commands.parse('bugc.preview',muse_spec())
    engine=executor.Executor(executor.Account.current(),[cmd])
    assert 'bugc.preview' in engine.specs()
    r=engine.run_drop_in(cmd,{"action":"come","rule":"report","scene":"blocked"})
    assert r['ok'] and r['payload']==preview("come","report","blocked"),r
    print("OK  Muse Linux SDK")

if __name__ == "__main__":
    test_logic()
    if "--tags" in sys.argv: test_tags()
    if "--mcp" in sys.argv: asyncio.run(test_mcp())
    if "--muse" in sys.argv: test_muse()
