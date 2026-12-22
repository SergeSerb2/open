#include "open/agents/words.h"

#include <algorithm>
#include <array>
#include <iterator>
#include <optional>
#include <utility>

#include "third_party/icu/source/common/unicode/uchar.h"
#include "third_party/icu/source/common/unicode/unorm2.h"
#include "third_party/icu/source/common/unicode/uscript.h"
#include "third_party/icu/source/common/unicode/ustring.h"
#include "third_party/icu/source/common/unicode/utf16.h"

namespace open_desktop::agents {
namespace {

// `word` is a whole word and `stem*` the start of one. `+word` counts only with
// more text: "Cancel" closes a dialog, "Cancel subscription" does not. `=word`
// counts only alone: "Post" sends, "Next post" does not. With more text the
// name is unclear then. `a_b` are two words in a row. Chinese, Japanese and
// Korean match anywhere.
constexpr char16_t kPay[] =
    u"buy buys purchas* pay pays payment* checkout check_out =order "
    u"place_order order_now reorder preorder subscribe =subscription donat* renew* bid "
    u"bids =book book_now booking reserve rent sell trade invest transfer* "
    u"withdraw* deposit* upgrade acheter achetez achat* payer payez regler "
    u"reglez paiement* commander commandez =commande abonner abonnez "
    u"reserver reservez faire_un_don louer virement* transferer encherir "
    u"vendre souscrire deposer comprar =compra finalizar_compra compre comprarlo pagar paga "
    u"pague pago pagos =pedido realizar_pedido pedir suscribir* suscribete abonar reservar "
    u"reserva donar donacion alquilar transferir vender contratar renovar "
    u"pujar kauf* einkauf* verkauf* bezahl* =zahlen jetzt_zahlen "
    u"zahlung* kostenpflichtig erwerben aufladen einzahl* auszahl* bestell* "
    u"kasse abonnier* spenden buchen buchung reservier* mieten uberweis* "
    u"abheben =bieten gebot pagamento* assinar assine doar doacao alugar "
    u"sacar encomendar inscrever* acquist* iscriv* comprare "
    u"pagare ordina ordinare =ordine abbona* donare donazione prenota* "
    u"noleggia* trasferisci bonifico preleva* vendi ਖਰੀਦ* ਖ਼ਰੀਦ* ਭੁਗਤਾਨ* "
    u"ਆਰਡਰ* ਅਦਾ ਅਦਾਇਗੀ* ਦਾਨ ਪੇਮੈਂਟ* ਗਾਹਕ_ਬਣੋ ਬੁੱਕ* ਬੁਕ* ਸਬਸਕ੍ਰਾਈਬ* "
    u"ਟ੍ਰਾਂਸਫਰ* ਵੇਚ* खरीद* ख़रीद* भुगतान* पेमेंट* रिचार्ज* ऑर्डर* आर्डर* "
    u"अदा दान बुक* सब्सक्राइब* सदस्यता* ट्रांसफर* ट्रांसफ़र* निकाल* बेच* "
    u"चेकआउट* 购买 購買 =买 =買 付款 付费 付費 支付 结账 結帳 結賬 结算 結算 下单 下單 订购 訂購 预订 預訂 预定 "
    u"預定 订阅 訂閱 捐赠 捐贈 捐款 转账 轉帳 轉賬 提现 提現 充值 续费 續費 开通 開通 汇款 匯款 缴费 繳費 打赏 打賞 搶購 "
    u"抢购 出售 =卖 =賣 購入 買う 買い =注文 注文する 注文を確定 レジに進む 契約 チャージ 入金 支払 決済 =レジ 予約 申し込 "
    u"申込 購読 寄付 送金 振込 振り込 出金 入札 課金 チェックアウト 売却 구매 입금 결재 구입 결제 주문 지불 예약 구독 기부 "
    u"후원 송금 이체 출금 충전 입찰 판매";

constexpr char16_t kDelete[] =
    u"delet* remov* eras* discard* destroy* unsubscrib* opt_out +cancel "
    u"=trash empty_trash +clear reset* wipe purge terminate deactivat* "
    u"close_account revoke* uninstall* supprim* effac* retirer enlever "
    u"+annuler resilier detruire desactiver desactivez desabonner* "
    u"desinscri* vider =corbeille reinitialiser eliminar elimina elimine "
    u"borrar borra borre quitar quita suprimir descartar +cancelar vaciar "
    u"=papelera anular desuscrib* dar_de_baja destruir desactivar "
    u"desinstalar restablecer losch* geloscht entfern* verwerf* kundig* "
    u"stornier* =papierkorb leeren zurucksetz* abbestell* widerruf* "
    u"vernicht* deaktivier* deinstallier* excluir exclua apagar apague "
    u"remover remova deletar desativar esvaziar =lixeira redefinir "
    u"cancella* eliminare disattiva* disinstalla* rimuov* +annulla svuota "
    u"=cestino scarta disdi* disiscriv* distrugg* revoca* ਮਿਟਾ* ਹਟਾ* ਡਿਲੀਟ* "
    u"+ਰੱਦ =ਖਾਲੀ ਖਾਲੀ_ਕਰੋ हटा* मिटा* डिलीट* +रद्द =खाली खाली_करें 删 刪 移除 清空 "
    u"清除 丢弃 丟棄 舍弃 捨棄 退订 退訂 +取消 注销 註銷 销毁 銷毀 卸载 卸載 停用 重置 削除 消去 取り消 解約 退会 破棄 "
    u"ゴミ箱 クリア =解除 解除する アンインストール 配信停止 リセット 除去 +キャンセル 삭제 제거 지우기 비우기 휴지통 해지 "
    u"비활성화 수신거부 탈퇴 +취소 폐기 초기화";

constexpr char16_t kSend[] =
    u"send sends sending resend* =post post_comment post_reply publish* "
    u"share =reply submit* message =comment tweet* retweet* repost* invite* "
    u"=forward upload =apply broadcast* announce* notify vote envoyer "
    u"envoyez envoie envoi renvoyer publier publiez partager partagez "
    u"repondre repondez soumettre commenter inviter transmettre diffuser "
    u"poster enviar envia envie envio mandar publica publicar publique "
    u"compartir comparte responder responde mensaje comentar invitar "
    u"reenviar senden sende absend* versend* zusend* ubersend* schick* "
    u"abschick* verschick* veroffentlich* teilen antwort* nachricht "
    u"einreich* kommentier* einlad* weiterleit* posten hochladen "
    u"compartilh* partilhar responda mensagem convidar encaminhar postar "
    u"submeter invia inviare invio spedi* pubblica pubblicare condivid* "
    u"rispond* messaggio manda commenta invita* inoltra* ਭੇਜ* ਪੋਸਟ* ਸਾਂਝ* "
    u"ਸ਼ੇਅਰ* ਜਵਾਬ* ਪ੍ਰਕਾਸ਼ਿਤ* ਸੁਨੇਹਾ* ਟਿੱਪਣੀ* ਸੱਦਾ* ਜਮ੍ਹਾ* ਸਬਮਿਟ* भेज* "
    u"पोस्ट* शेयर* साझा* जवाब* =उत्तर प्रकाशित* संदेश* मैसेज* टिप्पणी* "
    u"कमेंट* आमंत्र* सबमिट* जमा* ट्वीट* अपलोड* 发送 發送 传送 傳送 寄出 送出 发布 發布 發佈 "
    u"发表 發表 发帖 發帖 发消息 發消息 投票 申请 申請 分享 回复 回覆 回復 提交 评论 評論 留言 邀请 邀請 转发 轉發 "
    u"投稿 上传 上傳 送信 送る 送付 =公開 公開する 申請 共有 シェア 返信 提出 コメント 招待 転送 メッセージ ツイート ポスト "
    u"配信 応募 アップロード 보내 전송 발송 게시 공유 답장 답글 제출 댓글 초대 메시지 전달 올리기 업로드 발행 =등록 신청 "
    u"투표 신고";

constexpr char16_t kConfirm[] =
    u"confirm* approv* e_sign authoriz* authoris* finaliz* finalis* "
    u"sign_document valider validez approuver autoriser aprobar autorizar "
    u"validar bestatig* genehmig* autorisier* abschliess* freigeb* aprovar "
    u"concluir conferma* approva* autorizza* convalida* ਪੁਸ਼ਟੀ* ਮਨਜ਼ੂਰ* "
    u"ਕਨਫਰਮ* पुष्टि* कन्फर्म* कंफर्म* स्वीकृत* मंजूर* मंज़ूर* =确认 =確認 確認する "
    u"批准 授权 授權 核准 承認 許可 확정 승인";

// These say yes, but not to what.
constexpr char16_t kVague[] =
    u"ok okay yes continue proceed done go accept agree finish oui "
    u"continuer terminer accepter si continuar aceptar listo vale ja weiter "
    u"fertig akzeptieren sim aceitar pronto continua accetta fatto avanti "
    u"ਹਾਂ ਠੀਕ ਜਾਰੀ ਅੱਗੇ हाँ हां ठीक जारी आगे स्वीकार* 是 好 继续 繼續 完成 接受 同意 确定 "
    u"確定 はい 続け 続行 完了 예 확인 네 계속 동의 완료";

constexpr char16_t kLinkWords[] =
    u"delete* cancel* revoke* remove* destroy* unsubscribe* purchase* buy "
    u"checkout pay payment* transfer* withdraw* confirm* approve* "
    u"authorize*";

constexpr std::string_view kLanguages[] = {"en", "fr", "es", "de", "pt", "it",
                                           "pa", "hi", "zh", "ja", "ko"};
// The letters of those languages that are not a to z.
constexpr std::u16string_view kLatin = u"àâäáãåçéèêëíìîïñóòôöõúùûüÿßœæªº";

// A link with a longer text is a headline or a card, not an action.
constexpr size_t kMaxWords = 8;
constexpr size_t kMaxJoined = 24;

template <typename Visit>
void ForEach(std::u16string_view text, Visit visit) {
  for (size_t i = 0; i < text.size();) {
    UChar32 c;
    U16_NEXT(text, i, text.size(), c);
    visit(c);
  }
}

void Append(std::u16string& to, UChar32 c) {
  std::array<char16_t, 2> units;
  size_t size = 0;
  bool error = false;
  U16_APPEND(units, size, units.size(), c, error);
  if (!error) {
    to.append(units.data(), size);
  }
}

std::u16string Convert(const UNormalizer2* form, std::u16string_view text) {
  UErrorCode status = U_ZERO_ERROR;
  std::u16string out(text.size() * 6 + 16, u'\0');
  const int size = unorm2_normalize(form, text.data(), text.size(), out.data(),
                                    out.size(), &status);
  out.resize(U_SUCCESS(status) ? size : 0);
  return out;
}

// Letters without case, accents and invisible characters. Every other
// character becomes a space.
std::u16string Fold(std::u16string_view text) {
  UErrorCode status = U_ZERO_ERROR;
  const std::u16string parts =
      Convert(unorm2_getNFKDInstance(&status), text);
  std::u16string lower(parts.size() * 3 + 16, u'\0');
  status = U_ZERO_ERROR;
  lower.resize(u_strFoldCase(lower.data(), lower.size(), parts.data(),
                             parts.size(), U_FOLD_CASE_DEFAULT, &status));
  std::u16string out;
  ForEach(lower, [&](UChar32 c) {
    if ((c >= 0x300 && c <= 0x36F) ||
        u_hasBinaryProperty(c, UCHAR_DEFAULT_IGNORABLE_CODE_POINT)) {
      return;
    }
    const auto type = U_GET_GC_MASK(c);
    Append(out, type & (U_GC_L_MASK | U_GC_M_MASK | U_GC_N_MASK) ? c : u' ');
  });
  return out;
}

bool IsJoined(std::u16string_view text) {
  bool joined = false;
  ForEach(text, [&](UChar32 c) {
    UErrorCode status = U_ZERO_ERROR;
    const auto script = uscript_getScript(c, &status);
    joined |= script == USCRIPT_HAN || script == USCRIPT_HIRAGANA ||
              script == USCRIPT_KATAKANA || script == USCRIPT_HANGUL;
  });
  return joined;
}

std::vector<std::u16string> Split(std::u16string_view text, char16_t at) {
  std::vector<std::u16string> parts;
  while (!text.empty()) {
    const size_t end = std::min(text.find(at), text.size());
    if (end) {
      parts.emplace_back(text.substr(0, end));
    }
    text.remove_prefix(std::min(end + 1, text.size()));
  }
  return parts;
}

struct Entry {
  std::vector<std::u16string> words;
  bool stem = false;
  bool more = false;
  bool alone = false;
  bool joined = false;
};

std::vector<Entry> Read(std::u16string_view list) {
  std::vector<Entry> entries;
  for (std::u16string_view item : Split(list, u' ')) {
    Entry entry;
    entry.more = item.starts_with(u'+');
    entry.alone = item.starts_with(u'=');
    entry.stem = item.ends_with(u'*');
    item.remove_prefix(entry.more || entry.alone);
    item.remove_suffix(entry.stem);
    entry.joined = IsJoined(item);
    for (const auto& word : Split(item, u'_')) {
      entry.words.push_back(Fold(word));
    }
    entries.push_back(std::move(entry));
  }
  return entries;
}

struct Name {
  std::vector<std::u16string> words;
  std::u16string joined;  // Without spaces.
};

Name ReadName(std::u16string_view text) {
  const std::u16string folded = Fold(text);
  Name name{Split(folded, u' '), folded};
  std::erase(name.joined, u' ');
  return name;
}

bool IsAlone(const Name& name, const Entry& entry) {
  return entry.joined ? name.joined == entry.words[0]
                      : name.words.size() == entry.words.size();
}

bool Matches(const Name& name, const Entry& entry) {
  if (entry.joined) {
    return name.joined.contains(entry.words[0]) &&
           (!entry.more || name.joined.size() > entry.words[0].size());
  }
  if (entry.more && name.words.size() < 2) {
    return false;
  }
  return !std::ranges::search(name.words, entry.words,
                              [&](const auto& word, const auto& wanted) {
                                return entry.stem ? word.starts_with(wanted)
                                                  : word == wanted;
                              })
              .empty();
}

bool MatchesAny(const Name& name, const std::vector<Entry>& entries) {
  return std::ranges::any_of(
      entries, [&](const Entry& entry) { return Matches(name, entry); });
}

// True if the lists know the letters of the text. Null if it has none.
std::optional<bool> CanRead(std::u16string_view text) {
  UErrorCode status = U_ZERO_ERROR;
  bool letters = false;
  bool known = true;
  ForEach(Convert(unorm2_getNFCInstance(&status), text), [&](UChar32 c) {
    if (!u_isalpha(c)) {
      return;
    }
    letters = true;
    UErrorCode error = U_ZERO_ERROR;
    switch (uscript_getScript(c, &error)) {
      case USCRIPT_LATIN: {
        const UChar32 lower = u_tolower(c);
        known &= (lower >= 'a' && lower <= 'z') ||
                 (lower < 0xFFFF &&
                  kLatin.contains(static_cast<char16_t>(lower)));
        break;
      }
      case USCRIPT_HAN:
      case USCRIPT_HIRAGANA:
      case USCRIPT_KATAKANA:
      case USCRIPT_HANGUL:
      case USCRIPT_DEVANAGARI:
      case USCRIPT_GURMUKHI:
      case USCRIPT_COMMON:
      case USCRIPT_INHERITED:
        break;
      default:
        known = false;
    }
  });
  return letters ? std::optional(known) : std::nullopt;
}

bool KnowsLanguage(const std::vector<std::string>& languages) {
  bool any = false;
  for (const auto& tag : languages) {
    std::string language = tag.substr(0, tag.find_first_of("-_"));
    std::ranges::transform(language, language.begin(), [](char c) {
      return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 'a' - 'A') : c;
    });
    if (language.empty() || language == "und") {
      continue;
    }
    if (std::ranges::find(kLanguages, language) == std::end(kLanguages)) {
      return false;
    }
    any = true;
  }
  return any;
}

}  // namespace

Meaning ReadNames(const std::vector<std::u16string>& names,
                  const std::vector<std::string>& languages,
                  bool link) {
  // Built once. It lives as long as the browser.
  static const auto& lists =
      *new std::array<std::pair<Meaning, std::vector<Entry>>, 4>{
          {{Meaning::kPay, Read(kPay)},
           {Meaning::kDelete, Read(kDelete)},
           {Meaning::kSend, Read(kSend)},
           {Meaning::kConfirm, Read(kConfirm)}}};
  static const auto& vague = *new std::vector<Entry>(Read(kVague));

  Meaning meaning = Meaning::kUnclear;
  bool any = false;
  bool ordinary = KnowsLanguage(languages);
  for (const auto& text : names) {
    const Name name = ReadName(text);
    const bool headline =
        link && (name.words.size() > kMaxWords ||
                 (IsJoined(text) && name.joined.size() > 3 * kMaxJoined));
    for (const auto& [value, entries] : lists) {
      for (const auto& entry : entries) {
        if (!Matches(name, entry)) {
          continue;
        }
        ordinary = false;
        if (!headline && (!entry.alone || IsAlone(name, entry))) {
          meaning = std::max(meaning, value);
        }
      }
    }
    if (const auto known = CanRead(text)) {
      any = true;
      ordinary = ordinary && *known &&
                 std::ranges::none_of(vague, [&](const Entry& entry) {
                   // One character is a part of many words.
                   return entry.joined && entry.words[0].size() == 1
                              ? IsAlone(name, entry)
                              : Matches(name, entry);
                 });
    }
  }
  return meaning == Meaning::kUnclear && any && ordinary ? Meaning::kOrdinary
                                                         : meaning;
}

bool LinkActs(std::u16string_view path) {
  static const auto& words = *new std::vector<Entry>(Read(kLinkWords));
  return MatchesAny(ReadName(path), words);
}

}  // namespace open_desktop::agents
