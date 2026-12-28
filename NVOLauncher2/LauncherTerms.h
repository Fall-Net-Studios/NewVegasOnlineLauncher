#pragma once

#include "LauncherScreens.h"

inline const TermsBlock kTermsAndRules[] = {
    { "Terms And Conditions", nullptr },
    { "1. No Refunds",
      "All purchases made can be refunded in a 7 day time period" },
    { "2. Closed Source",
      "The Mod is proprietary software. The source code is not publicly available and may not be copied, modified, "
      "distributed, or reverse-engineered without explicit written permission from the author. NVO will still try to "
      "release code, but we cannot ensure it's stable, properly functioning or complete. Parts of code released may be "
      "cut out due to security concerns." },
    { "3. Usage License",
      "You are granted a limited, non-transferable license to use the Mod for personal entertainment purposes only. Any "
      "commercial use, resale, or distribution of the Mod is strictly prohibited." },
    { "4. Disclaimer",
      "The Mod is provided \"as-is.\" The author is not responsible for any damage, data loss, or issues caused by using "
      "the mod. Use at your own risk." },
    { "5. Updates and Support",
      "Updates may be provided at the author's discretion. There is no obligation to provide ongoing support, updates, "
      "or compatibility fixes." },
    { "6. NV:O's Permissions",
      "By using the launcher, NV:O will not access your Discord, Steam or Windows account. A Fall-Net account holds your "
      "username, a scrambled (hashed) copy of your password that nobody can read back, and, only if you give one, your "
      "email, which is used for nothing but codes for your account. If you link Steam or Discord, NV:O also keeps their "
      "IDs, which are public information, so you can log in with them. To catch alt accounts and ban evasion, the "
      "launcher sends a random code it made the first time it ran (kept in %LOCALAPPDATA%\\NVO), and NV:O notes the "
      "connection (IP) you log in from for 90 days. Both are stored scrambled, nothing about your PC or its hardware is "
      "read, and accounts that share that code with a banned account cannot play. NV:O will require admin permissions to make the "
      "launcher versatile and be able to be used anywhere. NV:O will not in any way publish or sell your information to "
      "any 3rd party." },
    { "7. Acceptance",
      "By using the Mod, you acknowledge that you have read, understood, and agreed to these terms and the ones in #rules" },

    { "Rules", nullptr },
    { "1. Be Respectful:",
      "NV:O has a zero-tolerance policy for excessive drama or spam. You may be given 1 strike for breaking this rule." },
    { "2. Discrmination and roleplaying standards:",
      "Players are permitted to be hostile or discriminatory if they are behaving in-character. Discrimination is only "
      "permitted towards Ghouls, Mutants, and creatures in the wasteland. Players may not discriminate on characters based "
      "on their race, in-game or real, ethnicity or gender, even if they are of the same ethnicity themselves. You may be "
      "given 3 strikes for breaking this rule." },
    { "3. Mininum Age",
      "All players must be 13 or older. Any individual who is under 13 is violating ToS and will be reported to Discord. "
      "Additionally, a temporary ban lasting until the age requirement is met will be applied." },
    { "4. No cheating, hacking, modification, or external distribution:",
      "Players must not modify, distribute, or share any files associated with NV:O without explicit permission from the "
      "owner. Players will not exploit bugs for an advantage and are encouraged to report any bugs found in the game. You "
      "may be given 2 strikes for intentional bug abuse, 3 strikes for repeated bug abuse after verbal warn or a permanent "
      "ban for cheating/distribution of code." },
    { "5. Don't be Toxic:",
      "You can attack people with impunity, but be respectful. Don't harass, insult, or do things in either Discord or "
      "in-game after attacking someone. Likewise, be respectful even if you are attacking someone's faction, character, "
      "or other things in-game. The rules inside the discord are applied in-game too and you'll be punished accordingly." },
    { "6. One Account per Player:",
      "Players must not own multiple Fall-Net accounts or use multiple accounts on any Fall-Net affiliated Discord server or game. "
      "For exceptions, contact staff via a ticket. If we find you have an unauthorized alt account, you may be permanently "
      "banned." },
    { "7. In-Game behavior:",
      "Don't spawn-camp, be toxic, or do things that disrupt other people's ability to play the game. You may be given 2 "
      "strikes for breaking this rule." },
    { "8. Promotion",
      "Promotion is disallowed anywhere outside of the #promotion and unknown channel. For partnerships, contact the "
      "advertisement team. You may be given 1 strike for breaking this rule." },
    { "9. Leave Politics Out",
      "IRL politics should be left out of the game or discord. Please do not share your political views, ideas, debates, "
      "or anything related. Additionally, you are not allowed to impersonate IRL political figures. You may still be able "
      "to use political figures for dark humour. Fallout and NV:O related politics are allowed. You may get 1 strike for "
      "breaking this rule." },
    { "10. NSFW Content",
      "NSFW content should be left out of the discord or game. You may not do Erotic RolePlay (ERP), Post porn, or "
      "anything considered \"NSFW\"; this includes light NSFW (such as softcore, or twerking). Pedophilia, sexual "
      "fantasies, or porn links are extremely prohibited and you may get permanently banned for posting these. As for the "
      "rest, you will get 2 strikes." },
    { "11. Raiding And Defamation",
      "NV:O has zero tolerance towards raids and defamation. Raids will be reported to discord and the associated users "
      "and their mains will be permanently banned with no chance to appeal. Defamation is illegal and you will be "
      "permanently banned for it. If theres a major defamation attempt, further action may be taken." },
    { "12. Limits Of Dark Humour",
      "if dark humour is targetted towards someone and they state that they do not want it, you should delete it. Dark "
      "humour must still follow all the rules above." },

    { "Suggestions", nullptr },
    { "",
      "Before suggesting or requesting faction content, if you are linking a mod, please make sure it's modifications, "
      "upload, and sharing permissions are green." },
};

inline const int kTermsAndRulesCount = (int)(sizeof(kTermsAndRules) / sizeof(kTermsAndRules[0]));
