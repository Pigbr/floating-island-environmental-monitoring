/**
  ******************************************************************************
  * @file    network_data_params.c
  * @author  AST Embedded Analytics Research Platform
  * @date    2026-05-11T13:07:20+0800
  * @brief   AI Tool Automatic Code Generator for Embedded NN computing
  ******************************************************************************
  * Copyright (c) 2026 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  ******************************************************************************
  */

#include "network_data_params.h"


/**  Activations Section  ****************************************************/
ai_handle g_network_activations_table[1 + 2] = {
  AI_HANDLE_PTR(AI_MAGIC_MARKER),
  AI_HANDLE_PTR(NULL),
  AI_HANDLE_PTR(AI_MAGIC_MARKER),
};




/**  Weights Section  ********************************************************/
AI_ALIGNED(32)
const ai_u64 s_network_weights_array_u64[161] = {
  0x6666037f2637b6b7U, 0xabe9677f3bc0d130U, 0xf3747f071af349afU, 0x373e88f914f29cb3U,
  0x81bd3afc7f4d60e0U, 0xa0c516b781cccf87U, 0xa7837f41327f2262U, 0xb93f18b787d6e27fU,
  0xc8c7d217bdbd7f9eU, 0x2c00000028U, 0xd00000009U, 0xffffffe90000002eU,
  0xfffffff60000002bU, 0xa971a5562ea459d2U, 0x9881c96cd1fa4854U, 0x7dcce00eaf68c7b5U,
  0xf5c12f7f0481753bU, 0xb2a2080dd172cf04U, 0x4dea81ffeed243f3U, 0x2228d3e0aed7ce50U,
  0x7f511f84c6d2ecacU, 0xe3098f4981cf817fU, 0x0U, 0x0U,
  0x0U, 0x0U, 0x8133eadd2e08e706U, 0x7f15ee0412e0fcc4U,
  0x2152ed48697fb08dU, 0x23647f29fb3ea8d5U, 0x597f41d8ace2f10eU, 0x5a812e510d3edd53U,
  0x45c41fbbb5887f46U, 0xeec5f97016ae81e9U, 0x6d817e2c08ec98b9U, 0x7f0353ffe45c104fU,
  0x3b3ad9bc8c467fc8U, 0x8165423d03c6f411U, 0x36aab4897fe91b22U, 0x3f56efde7fdb2682U,
  0xb0b883bad17b2e7fU, 0x3aee35fbc0749581U, 0xfffffff5fffffffaU, 0x1400000006U,
  0x1fffffff1U, 0xffffffe60000000dU, 0xfffffff3ffffffe0U, 0x36ffffffe8U,
  0x28ffffffceU, 0x4ffffffedU, 0x2e11ee19478a399eU, 0xc37257c7861f867fU,
  0x23cbcaf00ecf7f81U, 0xcb7f3a599b60a95aU, 0x1af4f5344ae32ccfU, 0xda6e1b34b6fae375U,
  0xe4d35a510bea5608U, 0xa56ab981b1bc8130U, 0x3cfb2d7f56d73b75U, 0xfeebd0d781e6a075U,
  0x23ebe86b0290f830U, 0xdd87f5c4bac8e53dU, 0x97848129619d0208U, 0xa80b7fc34781eddfU,
  0x818189f37f813402U, 0x8a5a63771dc21aafU, 0xb8e9cc2f5988190fU, 0x81425ea2eba2dd8aU,
  0x0U, 0x0U, 0x0U, 0x0U,
  0x0U, 0x0U, 0x0U, 0x0U,
  0x9d02f2c1fb48f581U, 0xfa3b13e0a0afc073U, 0x7fb9290ff69dbf0eU, 0xc042b91ba746e726U,
  0xf6d4161dd11ff6dfU, 0xbce9efed7fd632beU, 0xf0f3fb5694625f81U, 0xf40a4e12ead7e153U,
  0x43081a3019b9047fU, 0xc91ac00ee50e0bd3U, 0x72e0bff1cdfec17U, 0xefc401f2c67f123cU,
  0x8be6a75bc74e7fd3U, 0x734e70c6e0c5ec2fU, 0x6721d0a44ecbfa81U, 0xc2825124e6c90512U,
  0x12e4080e2903167fU, 0xbc1f080d01e534e2U, 0x8100122021e42433U, 0x14de0d13aec6fc18U,
  0x6ed6cc8c7fed97efU, 0xf7dafb15adf02027U, 0x65c49db03c81dc49U, 0x97e1413965d40e83U,
  0xe6851b3765cba812U, 0x88c6231aecf47f18U, 0xd9a153457681d07aU, 0x88f3c0322320681aU,
  0x240ae8ea81410795U, 0x33256be53adb2d27U, 0xa815d0f2c54d539cU, 0x2017fe35ea0c814aU,
  0x51053c30dd3f197fU, 0xf1d0a1f2e6b6d947U, 0x9be8b213bef1fbb3U, 0x3e132abfc4ca8124U,
  0x2ce44534eafe037fU, 0x52d18bbff6e5a122U, 0x7589a9e87ffc9e44U, 0xdeda3a76b3d4571aU,
  0x890d9afbf5411d81U, 0x322707fb27400d12U, 0x40c9d8291bc1ce7fU, 0xcc1ecfef21e92d17U,
  0xab2bd76207be5897U, 0x5e1627fdc0ca64eU, 0x40f614703f63d64U, 0xf6c881c1d5c29707U,
  0x811e21fadc2258feU, 0x344629bfa6a38264U, 0x81eef9de2cf8f037U, 0x3e6dcd0cfc7b9e1U,
  0x51ca41e6ec35159fU, 0x2dfe0c27391281f2U, 0xed15291c811e1fa9U, 0x663c4ad31fcbd15eU,
  0xb30fc6de391afe81U, 0x81f1bf6ee26aaf9U, 0xf00e3c3b05efcd7fU, 0xe5b2da1f1415ce48U,
  0x7fc1e6a1f0a01dcbU, 0xa8a2804e53616f1U, 0x17057736ba08397fU, 0xfdd3afefd9d30231U,
  0x30ffffffd3U, 0xffffffd900000026U, 0x200000001eU, 0x1ffffffdfU,
  0xffffffef00000010U, 0x120000001bU, 0x1c00000023U, 0xffffffedffffffe6U,
  0xffffffd9ffffffe0U, 0x33fffffff0U, 0xcffffffe1U, 0xffffffe3ffffffebU,
  0xfffffff9ffffffe2U, 0xffffffd8ffffffc8U, 0xffffffdf00000001U, 0xffffffee00000014U,
  0x5abb2b3fdc2030ddU, 0xeccc3a256060e835U, 0xd8ca35b854cfe0e1U, 0xb63a81e6e8b0dcdcU,
  0x7dU,
};


ai_handle g_network_weights_table[1 + 2] = {
  AI_HANDLE_PTR(AI_MAGIC_MARKER),
  AI_HANDLE_PTR(s_network_weights_array_u64),
  AI_HANDLE_PTR(AI_MAGIC_MARKER),
};

