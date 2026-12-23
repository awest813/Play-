#pragma once

//Only built for WebAssembly
namespace WasmFunctions
{
	//Has to be called once, before anything is compiled by the recompilers
	void Register();
}
